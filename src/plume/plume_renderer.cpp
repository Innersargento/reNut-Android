#include "plume_renderer.h"
#include "platform/adpf.h"
#include "platform/log.h"
#include "platform/settings.h"

#include "presenter.h"
#include "plume_vulkan.h"
#include "plume/shaders/host_shaders.h"
#include "spirv_clip_distance.h"
#include "spirv_descriptor_sets.h"
#include "spirv_int64.h"
#include "spirv_vertex_inputs.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <unordered_map>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <chrono>
#include <sstream>
#include <stdexcept>
#include <system_error>
#include <vector>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>


// The session's own Vulkan loader (the bundled driver), opened by android_vulkan_loader.cpp.
void* renutXenosVulkanSymbol(const char* name);
void renutSetPlumeVulkanEntry(PFN_vkGetInstanceProcAddr entry);







namespace renut {
using namespace plume;

namespace {
std::mutex instance_mutex;
std::unique_ptr<PlumeRenderer> instance;

void Require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}

}  // namespace

struct PlumeRenderer::State {
  std::string gpu;
  std::unique_ptr<VulkanInterface> api;
  std::unique_ptr<RenderDevice> device;
  // The GPU time of each frame, for ADPF (platform/adpf.h): two timestamps per slot, one as the frame's
  // submission starts (once the work queued before it is done, so a frame waiting behind the last one is not
  // counted) and one after it. Declared after `device`, so it goes before it.
  struct GpuTimer {
    VkDevice vk = VK_NULL_HANDLE;
    VkQueryPool pool = VK_NULL_HANDLE;
    double ns_per_tick = 0.0;
    uint64_t mask = 0;  // the timestamp's valid bits
    ~GpuTimer() {
      if (pool) vkDestroyQueryPool(vk, pool, nullptr);
    }
  } gpu_timer;
  std::unique_ptr<RenderCommandQueue> queue;
  // One set per frame in flight. A slot's fence guards everything that frame submitted, including the command
  // list the processor recorded into it, so reusing a slot means waiting on it first (and on what the presenter
  // drew of it).
  struct Slot {
    std::unique_ptr<RenderCommandFence> fence;
    bool pending = false;
    // gpu_timer: the lists that reset the slot's two queries and write the first, and write the second, and
    // whether the submission now on the slot wrote both.
    std::unique_ptr<RenderCommandList> timer_begin, timer_end;
    bool timed = false;
  };
  std::array<Slot, kPlumeFramesInFlight> slots;
  // The swapchain, the pass that draws each frame onto it and the thread that presents (presenter.h). Declared
  // after the queue, so it goes before it.
  std::unique_ptr<Presenter> presenter;
  // Makes gpu_timer and the slots' lists, where the graphics queue has timestamps and ADPF may use them.
  void StartGpuTimer() {
    const auto& settings = renut::GetSettings();
    if (!settings.adpf.Get() || !settings.adpf_gpu_time.Get()) return;
    auto* vulkan = static_cast<VulkanDevice*>(device.get());
    const VkPhysicalDeviceLimits& limits = vulkan->physicalDeviceProperties.limits;
    uint32_t family_count = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vulkan->physicalDevice, &family_count, nullptr);
    std::vector<VkQueueFamilyProperties> families(family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(vulkan->physicalDevice, &family_count, families.data());
    const uint32_t family = vulkan->queueFamilyIndices[0];  // Plume's DIRECT queue, the one frames go to
    const uint32_t bits = family < family_count ? families[family].timestampValidBits : 0;
    if (!bits || !(limits.timestampPeriod > 0.f)) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume: no GPU timestamps on this queue; ADPF gets the CPU time only");
      return;
    }
    VkQueryPoolCreateInfo info{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    info.queryType = VK_QUERY_TYPE_TIMESTAMP;
    info.queryCount = 2 * kPlumeFramesInFlight;
    VkQueryPool pool = VK_NULL_HANDLE;
    if (vkCreateQueryPool(vulkan->vk, &info, nullptr, &pool) != VK_SUCCESS) return;
    for (Slot& slot : slots) {
      slot.timer_begin = queue->createCommandList();
      slot.timer_end = queue->createCommandList();
      if (!slot.timer_begin || !slot.timer_end) {
        for (Slot& other : slots) other.timer_begin.reset(), other.timer_end.reset();
        vkDestroyQueryPool(vulkan->vk, pool, nullptr);
        return;
      }
    }
    gpu_timer.vk = vulkan->vk;
    gpu_timer.pool = pool;
    gpu_timer.ns_per_tick = double(limits.timestampPeriod);
    gpu_timer.mask = bits >= 64 ? ~uint64_t(0) : (uint64_t(1) << bits) - 1;
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume times each frame on the GPU for ADPF ({} ns a tick, {} bits)",
                    limits.timestampPeriod, bits);
  }

  // A slot's fence has signalled: its frame's GPU time goes to ADPF.
  void ReadGpuTime(uint32_t index) {
    Slot& slot = slots[index];
    if (!slot.timed) return;
    slot.timed = false;
    uint64_t ticks[2] = {};
    if (vkGetQueryPoolResults(gpu_timer.vk, gpu_timer.pool, 2 * index, 2, sizeof(ticks), ticks, sizeof(uint64_t),
                              VK_QUERY_RESULT_64_BIT) != VK_SUCCESS) {
      return;
    }
    const uint64_t elapsed = (ticks[1] - ticks[0]) & gpu_timer.mask;
    renut::adpf::OnGpuFrame(int64_t(double(elapsed) * gpu_timer.ns_per_tick));
  }

  // Background: the frame loop parks while `paused`.
  std::mutex pause_mutex;
  std::condition_variable pause_cv;
  bool paused = false;
  bool stopping = false;
  void WaitWhilePaused() {
    std::unique_lock lock(pause_mutex);
    pause_cv.wait(lock, [this] { return !paused || stopping; });
  }

  ~State() {
    presenter.reset();
    if (device) {
      vkDeviceWaitIdle(static_cast<VulkanDevice*>(device.get())->vk);
    }
    for (auto& slot : slots) slot = {};
    queue.reset();
    device.reset();
    api.reset();
  }
};

namespace {

// The pipeline cache kept on disk between runs. Plume passes no cache, which
// makes the driver recompile every pipeline on every launch: the first pass
// through Showdown Town spent 67% of its frame time inside
// vkCreateGraphicsPipelines, and none of that work survived.
//
// Every pipeline Plume creates comes through the Vulkan layer at the end of this
// file (it stands in for the two vkCreate*Pipelines entry points). When the driver can be asked for a
// pipeline without compiling one (VK_EXT_pipeline_creation_cache_control), it
// is looked up in `shared` first, which holds everything compiled so far; one
// that is not there is compiled into an empty cache of its own and then merged
// into `shared` and into `delta`. So no lookup ever waits behind a compile, and
// what is written while the game runs is `delta` - what is new - instead of the
// whole blob: that grows past 300 MB, and copying it out held the driver's
// cache lock, and so every pipeline creation, for as long as the copy took.
// The delta is folded into the base file at launch once it is large.
//
// A driver without the extension gets the old arrangement: one cache, written
// whole.
struct PipelineCache {
  std::mutex mutex;  // loading; `path` and `delta` are set under it
  std::string path;
  std::atomic<VkDevice> device{VK_NULL_HANDLE};
  bool lookup = false;  // the driver honours FAIL_ON_PIPELINE_COMPILE_REQUIRED
  std::atomic<VkPipelineCache> shared{VK_NULL_HANDLE};
  VkPipelineCache delta = VK_NULL_HANDLE;
  // vkMergePipelineCaches wants its destination externally synchronized:
  // merges take these exclusively, lookups in `shared` take it shared.
  std::shared_mutex shared_merge;
  std::mutex delta_merge;
  std::atomic<bool> dirty{false};
  std::atomic<bool> saving{false};
  std::chrono::steady_clock::time_point saved{};
  std::atomic<uint64_t> found{0}, compiled{0};
};
PipelineCache pipeline_cache;

// What the Vulkan layer (end of the file) keeps: the entry points it replaced,
// and what it found out about the device.
struct VulkanLayerState {
  PFN_vkCreateDevice create_device = nullptr;
  PFN_vkCreateGraphicsPipelines create_graphics = nullptr;
  PFN_vkCreateComputePipelines create_compute = nullptr;
  PFN_vkCreateBuffer create_buffer = nullptr;
  PFN_vkCreateImage create_image = nullptr;
  PFN_vkCreateImageView create_image_view = nullptr;
  PFN_vkCreateShaderModule create_shader_module = nullptr;
  PFN_vkDestroyShaderModule destroy_shader_module = nullptr;
  PFN_vkQueueSubmit queue_submit = nullptr;
  PFN_vkWaitForFences wait_for_fences = nullptr;
  PFN_vkCreateSwapchainKHR create_swapchain = nullptr;
  PFN_vkCreateRenderPass create_render_pass = nullptr;
  bool installed = false;
  bool cache_control = false;               // VK_EXT_pipeline_creation_cache_control is on
  std::atomic<bool> buffer_address{false};  // buffers get the device address usage
  // The device takes the *_USCALED / *_SSCALED formats as vertex attributes (Turnip does; Qualcomm's own driver
  // has none of them, and compiles no vertex shader whose float input is fed an integer attribute). Known once
  // the device is made; without them the vertex modules are retyped (TypedVertexModule).
  std::atomic<bool> scaled_vertex{true};
  // The device has no 64-bit integers in shaders (shaderInt64; Qualcomm's own driver): the modules that make
  // their buffer addresses of them are rewritten for pairs of 32-bit ones (spirv_int64.h).
  std::atomic<bool> lower_int64{false};
  std::atomic<uint64_t> lowered{0}, not_lowered{0};
  // Qualcomm's own driver (VK_DRIVER_ID_QUALCOMM_PROPRIETARY).
  std::atomic<bool> qualcomm{false};
  // ARM's own driver (VK_DRIVER_ID_ARM_PROPRIETARY, the Mali-G52).
  std::atomic<bool> arm{false};
  // Mesa's Turnip (VK_DRIVER_ID_MESA_TURNIP).
  std::atomic<bool> turnip{false};
  // The device has no clip distances (shaderClipDistance): the modules lose their output (StripClipDistance).
  std::atomic<bool> no_clip_distance{false};
  std::atomic<uint64_t> unclipped{0};
  // The device's limits do not take the bindless heaps (the Mali-G52): the recompiled modules are rewritten for
  // a set of each draw's own textures (spirv_descriptor_sets.h, GpuBackend::DrawTextureSet).
  std::atomic<bool> per_draw_textures{false};
  std::atomic<uint64_t> per_draw_rewritten{0};
  // The device samples ETC2 but not BC: images and views of the BC formats are made in the ETC2/EAC format of
  // the same block size (EtcFormatOfBc), which the textures were transcoded to.
  std::atomic<bool> bc_as_etc2{false};
  // What the pipeline cache's file name carries for a driver other than Turnip ("-drv<id>"), set with the device.
  std::string cache_tag;
  // "GPU name, driver name and info, Vulkan version" for the HUD's driver line, set with the device.
  std::mutex driver_text_mutex;
  std::string driver_text;
  std::atomic<bool> device_lost{false};
};
VulkanLayerState layer;

}  // namespace

namespace {

// plume-pipelines.bin -> plume-pipelines.delta.bin
std::string DeltaPath(const std::string& path) {
  const std::string suffix = ".bin";
  if (path.size() > suffix.size() && path.compare(path.size() - suffix.size(), suffix.size(), suffix) == 0) {
    return path.substr(0, path.size() - suffix.size()) + ".delta.bin";
  }
  return path + ".delta";
}

VkPipelineCache CreateEmptyCache(VkDevice device) {
  VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
  VkPipelineCache cache = VK_NULL_HANDLE;
  if (vkCreatePipelineCache(device, &info, nullptr, &cache) != VK_SUCCESS) return VK_NULL_HANDLE;
  return cache;
}

// A cache seeded from `path`, read through a mapping rather than copied into
// memory first. A blob the driver does not recognise (another device or driver
// version) is ignored or refused, and the cache starts empty.
VkPipelineCache LoadCacheFile(VkDevice device, const std::string& path, size_t* bytes) {
  *bytes = 0;
  void* data = nullptr;
  size_t size = 0;
  const int fd = path.empty() ? -1 : open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if (fd >= 0) {
    struct stat st {};
    if (fstat(fd, &st) == 0 && st.st_size > 0) {
      void* mapped = mmap(nullptr, size_t(st.st_size), PROT_READ, MAP_PRIVATE, fd, 0);
      if (mapped != MAP_FAILED) {
        madvise(mapped, size_t(st.st_size), MADV_SEQUENTIAL);
        data = mapped;
        size = size_t(st.st_size);
      }
    }
    close(fd);
  }
  VkPipelineCacheCreateInfo info{VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
  info.initialDataSize = size;
  info.pInitialData = data;
  VkPipelineCache cache = VK_NULL_HANDLE;
  if (vkCreatePipelineCache(device, &info, nullptr, &cache) == VK_SUCCESS) {
    *bytes = size;
  } else {
    cache = CreateEmptyCache(device);
  }
  if (data) munmap(data, size);
  return cache;
}

// Writes `cache` beside `path` and renames it over: Android kills the process
// without warning, and a truncated blob is one the driver rejects on the next
// run. The copy goes straight into a mapping of the file, so even the whole
// blob costs the process no memory of its own; the space is reserved first, so
// a full disk fails the write instead of faulting inside the copy.
bool WriteCacheFile(VkDevice device, VkPipelineCache cache, const std::string& path, size_t* written) {
  size_t size = 0;
  if (vkGetPipelineCacheData(device, cache, &size, nullptr) != VK_SUCCESS || !size) return false;
  // Room for what other threads add between the two calls.
  const size_t room = size + size / 16 + (size_t(1) << 20);
  const std::string temporary = path + ".tmp";
  const int fd = open(temporary.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
  if (fd < 0) return false;
  bool ok = false;
  if (posix_fallocate(fd, 0, off_t(room)) == 0) {
    void* map = mmap(nullptr, room, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map != MAP_FAILED) {
      size = room;
      ok = vkGetPipelineCacheData(device, cache, &size, map) == VK_SUCCESS;
      munmap(map, room);
    }
  } else {
    // A file system without fallocate: through memory, then.
    std::vector<uint8_t> data(room);
    size = room;
    ok = vkGetPipelineCacheData(device, cache, &size, data.data()) == VK_SUCCESS &&
         write(fd, data.data(), size) == ssize_t(size);
  }
  ok = ok && ftruncate(fd, off_t(size)) == 0;
  close(fd);
  ok = ok && std::rename(temporary.c_str(), path.c_str()) == 0;
  if (!ok) {
    std::remove(temporary.c_str());
  } else if (written) {
    *written = size;
  }
  return ok;
}

// Called with `mutex` held, before anything else can use the caches.
VkPipelineCache LoadPipelineCaches(VkDevice device) {
  PipelineCache& c = pipeline_cache;
  const auto start = std::chrono::steady_clock::now();
  size_t base_bytes = 0, delta_bytes = 0, folded = 0;
  VkPipelineCache shared = LoadCacheFile(device, c.path, &base_bytes);
  if (shared == VK_NULL_HANDLE) return VK_NULL_HANDLE;
  if (c.lookup) {
    const std::string delta_path = DeltaPath(c.path);
    VkPipelineCache delta = LoadCacheFile(device, delta_path, &delta_bytes);
    if (delta != VK_NULL_HANDLE) vkMergePipelineCaches(device, shared, 1, &delta);
    // Once the delta is a sizeable part of the whole, it goes into the base file:
    // written here, before `shared` is handed out, so no lookup waits on the copy.
    // Capped, so the delta written while the game runs stays small.
    const size_t fold_at = std::max(size_t(8) << 20, std::min(size_t(32) << 20, base_bytes / 4));
    if (delta_bytes > fold_at && !c.path.empty() &&
        WriteCacheFile(device, shared, c.path, &folded)) {
      std::remove(delta_path.c_str());
      if (delta != VK_NULL_HANDLE) vkDestroyPipelineCache(device, delta, nullptr);
      delta = VK_NULL_HANDLE;
    }
    c.delta = delta != VK_NULL_HANDLE ? delta : CreateEmptyCache(device);
    // Nowhere to keep what is new: back to one cache, written whole.
    if (c.delta == VK_NULL_HANDLE) c.lookup = false;
  }
  const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
  REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume pipeline cache {} ({} KB from disk, {} KB of it new since the last fold; {}{} ms; {})",
              base_bytes || delta_bytes ? "carregado" : "criado", (base_bytes + delta_bytes) >> 10,
              delta_bytes >> 10, folded ? std::format("folded into {} KB, ", folded >> 10) : std::string(), ms,
              c.lookup ? "lookups without compiling" : "one cache, written whole");
  c.device.store(device);
  c.shared.store(shared, std::memory_order_release);
  return shared;
}

VkPipelineCache SharedPipelineCache(VkDevice device) {
  PipelineCache& c = pipeline_cache;
  VkPipelineCache shared = c.shared.load(std::memory_order_acquire);
  if (shared != VK_NULL_HANDLE && c.device.load() == device) return shared;
  std::lock_guard lock(c.mutex);
  shared = c.shared.load(std::memory_order_acquire);
  if (shared != VK_NULL_HANDLE && c.device.load() == device) return shared;
  return LoadPipelineCaches(device);
}

// Loading a large cache takes a while, so it starts as soon as both the device
// and the file are known, off the thread that boots the game. A pipeline asked
// for meanwhile waits for it, as it would have anyway.
void PreloadPipelineCache(VkDevice device) {
  if (device == VK_NULL_HANDLE) return;
  {
    std::lock_guard lock(pipeline_cache.mutex);
    if (pipeline_cache.path.empty() || pipeline_cache.shared.load() != VK_NULL_HANDLE) return;
  }
  std::thread([device] { SharedPipelineCache(device); }).detach();
}

void WritePlumePipelineCache() {
  PipelineCache& c = pipeline_cache;
  const VkPipelineCache shared = c.shared.load(std::memory_order_acquire);
  const VkDevice device = c.device.load();
  std::string path;
  {
    std::lock_guard lock(c.mutex);
    path = c.path;
  }
  if (shared == VK_NULL_HANDLE || path.empty()) return;
  c.dirty = false;
  bool ok = false;
  if (c.lookup) {
    // A snapshot of the delta, so a merge into it waits for the snapshot and
    // not for the copy.
    VkPipelineCache snapshot = CreateEmptyCache(device);
    if (snapshot != VK_NULL_HANDLE) {
      {
        std::lock_guard lock(c.delta_merge);
        vkMergePipelineCaches(device, snapshot, 1, &c.delta);
      }
      ok = WriteCacheFile(device, snapshot, DeltaPath(path), nullptr);
      vkDestroyPipelineCache(device, snapshot, nullptr);
    }
  } else {
    ok = WriteCacheFile(device, shared, path, nullptr);
  }
  if (!ok) c.dirty = true;
}
}  // namespace

void SetPlumePipelineCachePath(const std::string& path) {
  {
    std::lock_guard lock(pipeline_cache.mutex);
    // A cache per driver: each one refuses the other's blob, and the first fold under one would write the
    // other's file over with its own. Turnip keeps the name it always had. The device exists by now (the
    // renderer starts before the path is set).
    std::string tagged = path;
    const std::string suffix = ".bin";
    if (!layer.cache_tag.empty() && tagged.size() > suffix.size() &&
        tagged.compare(tagged.size() - suffix.size(), suffix.size(), suffix) == 0) {
      tagged.insert(tagged.size() - suffix.size(), layer.cache_tag);
    }
    pipeline_cache.path = tagged;
  }
  if (PlumeRenderer* renderer = PlumeRenderer::Get()) {
    PreloadPipelineCache(static_cast<VulkanDevice*>(renderer->device())->vk);
  }
}

// On a thread of its own. What is written is only what is new (see
// PipelineCache), so it can go out every few seconds; a driver without lookups
// still writes the whole blob, at most once a minute. `now` skips the wait, for
// when the app leaves the screen and may be killed.
void SavePlumePipelineCache(bool now) {
  PipelineCache& c = pipeline_cache;
  if (!c.dirty.load()) return;
  bool idle = false;
  if (!c.saving.compare_exchange_strong(idle, true)) return;
  const auto time = std::chrono::steady_clock::now();
  const auto interval = c.lookup ? std::chrono::seconds(15) : std::chrono::seconds(60);
  if (!now && c.saved.time_since_epoch().count() && time - c.saved < interval) {
    c.saving = false;
    return;
  }
  c.saved = time;
  std::thread([] {
    WritePlumePipelineCache();
    pipeline_cache.saving = false;
  }).detach();
}

bool PlumeScaledVertexFormats() { return layer.scaled_vertex.load(std::memory_order_relaxed); }

bool PlumeQualcommDriver() { return layer.qualcomm.load(std::memory_order_relaxed); }
bool PlumeArmDriver() { return layer.arm.load(std::memory_order_relaxed); }
bool PlumeTurnipDriver() { return layer.turnip.load(std::memory_order_relaxed); }
namespace {
void AttachmentWritesBarrier(VkCommandBuffer command_buffer);  // with the render pass layer below
}  // namespace
void PlumeAttachmentWritesBarrier(void* command_buffer) {
  AttachmentWritesBarrier(static_cast<VkCommandBuffer>(command_buffer));
}
std::string PlumeDriverText() {
  std::lock_guard lock(layer.driver_text_mutex);
  return layer.driver_text;
}
bool PlumePerDrawTextures() { return layer.per_draw_textures.load(std::memory_order_relaxed); }
void PlumeSetBcAsEtc2(bool on) { layer.bc_as_etc2.store(on, std::memory_order_relaxed); }

void PlumePipelineCacheCounts(uint64_t* found, uint64_t* compiled) {
  *found = pipeline_cache.found.load(std::memory_order_relaxed);
  *compiled = pipeline_cache.compiled.load(std::memory_order_relaxed);
}

void InstallVulkanLayer();
void VulkanLayerDeviceCreated(bool buffer_device_address);
namespace gpu {  // gpu/core/context.cpp
bool NeedsPerDrawTextures(const VkPhysicalDeviceLimits& limits);
std::string MissingDescriptorLimits(const VkPhysicalDeviceLimits& limits, const VkPhysicalDeviceFeatures& features);
}

PlumeRenderer::PlumeRenderer() : state_(std::make_unique<State>()) {}
PlumeRenderer::~PlumeRenderer() = default;

bool PlumeRenderer::IsAvailable() {
  return renutXenosVulkanSymbol("vkGetInstanceProcAddr") != nullptr;
}

bool PlumeRenderer::Start(PlumeWindow* window, std::string* error) {
  std::lock_guard lock(instance_mutex);
  if (instance) return true;
  if (!IsAvailable()) {
    const char* why = "Plume: nenhum carregador Vulkan neste sistema.";
    if (error) *error = why;
    REXLOG_CAT_ERROR(rex::log::renut, "Renut: {}", why);
    return false;
  }
  try {
    auto entry = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
        renutXenosVulkanSymbol("vkGetInstanceProcAddr"));
    Require(entry, "Plume: carregador Vulkan da sessão indisponível.");
    renutSetPlumeVulkanEntry(entry);
    std::unique_ptr<PlumeRenderer> renderer(new PlumeRenderer());
    auto& s = *renderer->state_;
    s.api = std::make_unique<VulkanInterface>();
    Require(s.api->isValid(), "Plume: instância Vulkan inválida.");
    // The instance has loaded the entry points; the layer replaces the few it
    // needs to see before the device is made.
    InstallVulkanLayer();
    s.device = s.api->createDevice("");
    Require(bool(s.device) && static_cast<VulkanDevice*>(s.device.get())->vk != VK_NULL_HANDLE,
            "Plume: dispositivo indisponível.");
    {
      // Plume calls the Vulkan 1.2 name, and volk resolved it from the instance only. A Vulkan 1.1
      // driver (Mali-G52 r34p0 on the Unisoc T618) has buffer device addresses as
      // VK_KHR_buffer_device_address alone: the core name is no entry point there and the first
      // call jumped to address 0. Asked of the device, under either name.
      const VkDevice vk_device = static_cast<VulkanDevice*>(s.device.get())->vk;
      auto address = reinterpret_cast<PFN_vkGetBufferDeviceAddress>(
          vkGetDeviceProcAddr(vk_device, "vkGetBufferDeviceAddress"));
      if (!address) {
        address = reinterpret_cast<PFN_vkGetBufferDeviceAddress>(
            vkGetDeviceProcAddr(vk_device, "vkGetBufferDeviceAddressKHR"));
      }
      vkGetBufferDeviceAddress = address;
      Require(address || !s.device->getCapabilities().bufferDeviceAddress,
              "Plume: vkGetBufferDeviceAddress indisponível.");
    }
    VulkanLayerDeviceCreated(s.device->getCapabilities().bufferDeviceAddress);
    s.gpu = s.device->getDescription().name;
    // Past the bindless heaps' limits each draw binds a set of its own textures; past even that, the
    // start is refused here with the reason on screen: past its limits the driver may fault in a loop (the
    // guest fault handler takes the signal) and the game stays on a black screen.
    const auto* vulkan_device = static_cast<VulkanDevice*>(s.device.get());
    const VkPhysicalDeviceLimits& limits = vulkan_device->physicalDeviceProperties.limits;
    VkPhysicalDeviceFeatures features{};
    vkGetPhysicalDeviceFeatures(vulkan_device->physicalDevice, &features);
    layer.per_draw_textures.store(gpu::NeedsPerDrawTextures(limits), std::memory_order_relaxed);
    if (layer.per_draw_textures.load(std::memory_order_relaxed)) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume {}: the bindless texture heaps are past its limits ({} sets, {} textures and {} "
                  "samplers a stage); each draw binds a set of its own textures",
                  s.gpu, limits.maxBoundDescriptorSets, limits.maxPerStageDescriptorSampledImages,
                  limits.maxPerStageDescriptorSamplers);
    }
    if (const std::string missing = gpu::MissingDescriptorLimits(limits, features); !missing.empty()) {
      const std::string why = "Plume: a GPU " + s.gpu + " não comporta o modelo de texturas do renderizador (" +
                              missing + ").";
      REXLOG_CAT_ERROR(rex::log::renut, "Renut: {}", why);
      Require(false, why.c_str());
    }
    s.queue = s.device->createCommandQueue(RenderCommandListType::DIRECT);
    Require(bool(s.queue), "Plume: fila indisponível.");
    for (auto& slot : s.slots) {
      slot.fence = s.device->createCommandFence();
      Require(bool(slot.fence), "Plume: falha ao alocar a apresentação.");
    }
    s.StartGpuTimer();
    s.presenter = std::make_unique<Presenter>(
        s.device.get(), s.api->instance, s.queue.get(), window,
        Presenter::DriverEntries{
            layer.create_shader_module ? layer.create_shader_module : vkCreateShaderModule,
            layer.destroy_shader_module ? layer.destroy_shader_module : vkDestroyShaderModule,
            layer.create_graphics ? layer.create_graphics : vkCreateGraphicsPipelines,
            layer.create_image_view ? layer.create_image_view : vkCreateImageView});
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume renderer started on {}", s.gpu);
    {
      std::lock_guard cache_lock(pipeline_cache.mutex);
      pipeline_cache.lookup = layer.cache_control;
    }
    PreloadPipelineCache(static_cast<VulkanDevice*>(s.device.get())->vk);
    instance = std::move(renderer);
    return true;
  } catch (const std::exception& e) {
    if (error) *error = e.what();
    REXLOG_CAT_ERROR(rex::log::renut, "Renut: {}", e.what());
    return false;
  }
}

void PlumeRenderer::Stop() {
  std::lock_guard lock(instance_mutex);
  instance.reset();
}

PlumeRenderer* PlumeRenderer::Get() { return instance.get(); }

void PlumeRenderer::SetClearColor(float r, float g, float b, float a) {
  state_->presenter->SetClearColor(r, g, b, a);
}

RenderDevice* PlumeRenderer::device() const { return state_->device.get(); }
RenderCommandQueue* PlumeRenderer::queue() const { return state_->queue.get(); }

void PlumeRenderer::WaitForSlot(uint32_t slot) {
  auto& s = *state_;
  const uint32_t index = slot % kPlumeFramesInFlight;
  auto& entry = s.slots[index];
  if (entry.pending) {
    s.queue->waitForCommandFence(entry.fence.get());
    entry.pending = false;
    s.ReadGpuTime(index);
  }
  if (s.presenter) s.presenter->WaitForSet(index);
}

void PlumeRenderer::WaitForAllSlots() {
  for (uint32_t i = 0; i < kPlumeFramesInFlight; ++i) WaitForSlot(i);
}

bool PlumeRenderer::PresentSamples() const { return state_->presenter->Samples(); }

void PlumeRenderer::SubmitAndPresent(RenderCommandList* frame, RenderTexture* source,
                                     uint32_t width, uint32_t height, uint32_t slot_index) {
  auto& s = *state_;
  // In the background the loop stops here, holding the finished frame.
  s.WaitWhilePaused();
  const uint32_t index = slot_index % kPlumeFramesInFlight;
  auto& slot = s.slots[index];
  // The caller waits before it reuses a slot, so this one is free by now.
  WaitForSlot(index);
  if (frame) {
    // On its own, waiting for nothing: the GPU starts it now, whether or not the compositor has an image free.
    // ADPF's GPU time: the first timestamp waits for everything queued before (the last frame still running),
    // the second for the frame.
    const bool timed = s.gpu_timer.pool != VK_NULL_HANDLE;
    if (timed) {
      slot.timer_begin->begin();
      VkCommandBuffer begin_cb = static_cast<VulkanCommandList*>(slot.timer_begin.get())->vk;
      vkCmdResetQueryPool(begin_cb, s.gpu_timer.pool, 2 * index, 2);
      vkCmdWriteTimestamp(begin_cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.gpu_timer.pool, 2 * index);
      slot.timer_begin->end();
      slot.timer_end->begin();
      vkCmdWriteTimestamp(static_cast<VulkanCommandList*>(slot.timer_end.get())->vk,
                          VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.gpu_timer.pool, 2 * index + 1);
      slot.timer_end->end();
    }
    const RenderCommandList* lists[] = {slot.timer_begin.get(), frame, slot.timer_end.get()};
    s.queue->executeCommandLists(timed ? lists : lists + 1, timed ? 3 : 1, nullptr, 0, nullptr, 0,
                                 slot.fence.get());
    slot.timed = timed;
    slot.pending = true;
  }
  s.presenter->Show(source, width, height, index);
}

void PlumeRenderer::PauseForBackground() {
  {
    std::lock_guard lock(state_->pause_mutex);
    state_->paused = true;
  }
  // Leaving the screen is when Android is most likely to kill the process.
  SavePlumePipelineCache(true);
}

void PlumeRenderer::SetPaused(bool paused) {
  {
    std::lock_guard lock(state_->pause_mutex);
    state_->paused = paused;
  }
  if (!paused) state_->pause_cv.notify_all();
}

void PlumeRenderer::ReleaseForShutdown() {
  {
    std::lock_guard lock(state_->pause_mutex);
    state_->stopping = true;
  }
  state_->pause_cv.notify_all();
}

bool PlumeRenderer::AttachWindow(PlumeWindow* window) {
  auto& s = *state_;
  if (!window || !s.presenter->AttachWindow(window)) return false;
  {
    std::lock_guard lock(s.pause_mutex);
    s.paused = false;
  }
  s.pause_cv.notify_all();
  return true;
}

void PlumeRenderer::SetSurfaceSize(PlumeWindow* window, uint32_t width, uint32_t height) {
  Presenter::SetSurfaceSize(window, width, height);
}

std::string PlumeRenderer::report() const {
  std::ostringstream out;
  out << "Plume: " << state_->gpu << ", quadros apresentados: " << state_->presenter->Frames();
  return out.str();
}


}  // namespace renut

namespace {
// Looks the pipeline up first and compiles it only if the cache misses it, into
// a cache of its own that is merged afterwards (see PipelineCache).
template <typename Info, typename Create>
VkResult CreatePipelines(VkDevice device, uint32_t count, const Info* infos, const VkAllocationCallbacks* allocator,
                         VkPipeline* pipelines, Create create) {
  using namespace renut;
  PipelineCache& c = pipeline_cache;
  const VkPipelineCache shared = SharedPipelineCache(device);
  if (!c.lookup || shared == VK_NULL_HANDLE || count != 1) {
    const VkResult result = create(device, shared, count, infos, allocator, pipelines);
    if (result == VK_SUCCESS) c.dirty = true;
    return result;
  }
  Info info = *infos;
  info.flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
  VkResult result;
  {
    std::shared_lock lock(c.shared_merge);
    result = create(device, shared, 1, &info, allocator, pipelines);
  }
  if (result != VK_PIPELINE_COMPILE_REQUIRED) {
    if (result == VK_SUCCESS) c.found.fetch_add(1, std::memory_order_relaxed);
    return result;
  }
  info.flags = infos->flags;
  VkPipelineCache own = CreateEmptyCache(device);
  result = create(device, own != VK_NULL_HANDLE ? own : shared, 1, &info, allocator, pipelines);
  if (own != VK_NULL_HANDLE) {
    if (result == VK_SUCCESS) {
      {
        std::unique_lock lock(c.shared_merge);
        vkMergePipelineCaches(device, shared, 1, &own);
      }
      {
        std::lock_guard lock(c.delta_merge);
        vkMergePipelineCaches(device, c.delta, 1, &own);
      }
      c.dirty = true;
    }
    vkDestroyPipelineCache(device, own, nullptr);
  }
  if (result == VK_SUCCESS) c.compiled.fetch_add(1, std::memory_order_relaxed);
  return result;
}
}  // namespace

// ---------------------------------------------------------------------------
// The Vulkan layer.
//
// Plume is used exactly as released. What the renderer needs from Vulkan and
// Plume's interface does not carry is done where Plume meets the driver, the
// way a Vulkan layer would: Plume calls the entry points through volk's global
// function pointers, so the few below are replaced once the instance has loaded
// them (InstallVulkanLayer), before the device is made.
//
//  - vkCreateDevice: enables VK_EXT_pipeline_creation_cache_control when the
//    driver has it, which is what lets a pipeline be asked for without being
//    compiled (the pipeline cache above).
//  - vkCreateGraphicsPipelines / vkCreateComputePipelines: the on-disk cache;
//    and, for graphics pipelines, what Plume's description cannot say: the
//    stencil reference and masks and the blend constants are dynamic state
//    (the Xbox sets them per draw), and the 8 and 16-bit integer vertex
//    attributes the shaders read as numbers are converted to float by the
//    hardware (the *_USCALED/_SSCALED formats Plume has no name for).
//  - vkCreateBuffer: storage buffers can also feed indirect draws and be
//    addressed by the shaders.
//  - vkQueueSubmit / vkWaitForFences: remember that the device was lost, which
//    every later call answers the same way.
// ---------------------------------------------------------------------------
namespace renut {
namespace {

// The vertex formats the renderer asks Plume for, by the names Plume has, and
// the Vulkan format each one stands for. UBYTE4/SHORT2/SHORT4 and the packed
// 2_10_10_10 arrive in the vertex shader as converted floats.
// The vertex modules of a device without the scaled vertex formats: the code of each as Plume made it, and the
// forms of it whose inputs are the integer vectors its attributes are (spirv_vertex_inputs.h), by the kinds of
// its 32 locations.
struct VertexModules {
  std::mutex mutex;
  // Every vertex module's code, the retyped forms' included (by their own handle).
  std::unordered_map<uint64_t, std::vector<uint32_t>> code;
  std::map<std::pair<uint64_t, std::string>, VkShaderModule> typed;
  uint64_t made = 0, refused = 0;
};
VertexModules vertex_modules;

uint64_t ModuleKey(VkShaderModule module) { return uint64_t(reinterpret_cast<uintptr_t>(module)); }

// 0 not an integer format, 1 signed, 2 unsigned.
uint32_t IntegerVertexFormat(VkFormat format) {
  switch (format) {
    case VK_FORMAT_R8G8B8A8_SINT:
    case VK_FORMAT_R16G16_SINT:
    case VK_FORMAT_R16G16B16A16_SINT:
    case VK_FORMAT_R32_SINT:
    case VK_FORMAT_R32G32_SINT:
    case VK_FORMAT_R32G32B32_SINT:
    case VK_FORMAT_R32G32B32A32_SINT:
      return 1;
    case VK_FORMAT_R8G8B8A8_UINT:
    case VK_FORMAT_R16G16_UINT:
    case VK_FORMAT_R16G16B16A16_UINT:
    case VK_FORMAT_R32_UINT:
    case VK_FORMAT_R32G32_UINT:
    case VK_FORMAT_R32G32B32_UINT:
    case VK_FORMAT_R32G32B32A32_UINT:
    case VK_FORMAT_A2B10G10R10_UINT_PACK32:
      return 2;
    default:
      return 0;
  }
}

// The form of `module` for these kinds, made once; null when it is not a vertex module the layer saw made or
// its inputs could not be retyped (the pipeline is then asked for as it was).
VkShaderModule TypedVertexModule(VkDevice device, VkShaderModule module, const uint8_t* kinds) {
  VertexModules& m = vertex_modules;
  std::lock_guard lock(m.mutex);
  const auto code = m.code.find(ModuleKey(module));
  if (code == m.code.end()) return VK_NULL_HANDLE;
  const auto key = std::make_pair(ModuleKey(module), std::string(reinterpret_cast<const char*>(kinds), 32));
  const auto found = m.typed.find(key);
  if (found != m.typed.end()) return found->second;
  VkShaderModule typed = VK_NULL_HANDLE;
  std::vector<uint32_t> words;
  if (spirv::RetypeVertexInputs(code->second, kinds, words)) {
    VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = words.size() * sizeof(uint32_t);
    info.pCode = words.data();
    if (layer.create_shader_module(device, &info, nullptr, &typed) != VK_SUCCESS) typed = VK_NULL_HANDLE;
  }
  if (typed != VK_NULL_HANDLE) {
    if (++m.made == 1) REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume vertex modules are retyped for their integer attributes");
    m.code[ModuleKey(typed)] = std::move(words);
  } else if (++m.refused <= 8) {
    REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume vertex module not retyped for its integer attributes");
  }
  m.typed.emplace(key, typed);
  return typed;
}

VKAPI_ATTR VkResult VKAPI_CALL LayerCreateShaderModule(VkDevice device, const VkShaderModuleCreateInfo* info,
                                                       const VkAllocationCallbacks* allocator,
                                                       VkShaderModule* module) {
  VkShaderModuleCreateInfo edited = *info;
  std::vector<uint32_t> per_draw, lowered;
  if (layer.per_draw_textures.load(std::memory_order_relaxed) && info->pCode &&
      spirv::RewritePerDrawTextures(info->pCode, info->codeSize / sizeof(uint32_t), per_draw)) {
    edited.pCode = per_draw.data();
    edited.codeSize = per_draw.size() * sizeof(uint32_t);
    if (layer.per_draw_rewritten.fetch_add(1) == 0) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume shader modules are rewritten for a texture set per draw (sets 0 and 1)");
    }
  }
  if (layer.lower_int64.load(std::memory_order_relaxed) && edited.pCode &&
      spirv::UsesInt64(edited.pCode, edited.codeSize / sizeof(uint32_t))) {
    if (spirv::LowerInt64(edited.pCode, edited.codeSize / sizeof(uint32_t), lowered)) {
      edited.pCode = lowered.data();
      edited.codeSize = lowered.size() * sizeof(uint32_t);
      if (layer.lowered.fetch_add(1) == 0) {
        REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume shader modules with 64-bit addresses are rewritten for pairs of 32-bit integers");
      }
    } else if (layer.not_lowered.fetch_add(1) < 8) {
      REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume shader module with 64-bit integers not rewritten ({} words)",
                  info->codeSize / sizeof(uint32_t));
    }
  }
  // A device without clip distances (the Mali-G68's driver): the modules lose their gl_ClipDistance output
  // (spirv_clip_distance.h), which that driver garbled the vertex position over.
  std::vector<uint32_t> unclipped;
  if (layer.no_clip_distance.load(std::memory_order_relaxed) && edited.pCode &&
      spirv::StripClipDistance(edited.pCode, edited.codeSize / sizeof(uint32_t), unclipped)) {
    edited.pCode = unclipped.data();
    edited.codeSize = unclipped.size() * sizeof(uint32_t);
    if (layer.unclipped.fetch_add(1) == 0) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume shader modules lose their clip distance output (the device has none)");
    }
  }
  const VkResult result = layer.create_shader_module(device, &edited, allocator, module);
  // The vertex modules' code is kept where retyped forms of them are made (a device without scaled formats).
  if (result == VK_SUCCESS && edited.pCode && !layer.scaled_vertex.load(std::memory_order_relaxed) &&
      spirv::IsVertexModule(edited.pCode, edited.codeSize / sizeof(uint32_t))) {
    std::lock_guard lock(vertex_modules.mutex);
    vertex_modules.code[ModuleKey(*module)].assign(edited.pCode, edited.pCode + edited.codeSize / sizeof(uint32_t));
  }
  return result;
}

VKAPI_ATTR void VKAPI_CALL LayerDestroyShaderModule(VkDevice device, VkShaderModule module,
                                                    const VkAllocationCallbacks* allocator) {
  {
    VertexModules& m = vertex_modules;
    std::lock_guard lock(m.mutex);
    if (m.code.erase(ModuleKey(module))) {
      for (auto it = m.typed.lower_bound({ModuleKey(module), std::string()});
           it != m.typed.end() && it->first.first == ModuleKey(module);) {
        if (it->second != VK_NULL_HANDLE) {
          m.code.erase(ModuleKey(it->second));
          layer.destroy_shader_module(device, it->second, nullptr);
        }
        it = m.typed.erase(it);
      }
    }
  }
  layer.destroy_shader_module(device, module, allocator);
}

VkFormat LayerVertexFormat(VkFormat format) {
  // A device without the scaled formats keeps the integer ones, and the vertex module is given integer inputs
  // that it converts itself (TypedVertexModule). The unsigned scaled 2_10_10_10 is then the packed integer.
  if (!layer.scaled_vertex.load(std::memory_order_relaxed)) {
    switch (format) {
      case VK_FORMAT_R8G8_UINT: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
      case VK_FORMAT_R8G8_SINT: return VK_FORMAT_A2B10G10R10_UINT_PACK32;
      default: return format;
    }
  }
  switch (format) {
    case VK_FORMAT_R8G8B8A8_UINT: return VK_FORMAT_R8G8B8A8_USCALED;
    case VK_FORMAT_R8G8B8A8_SINT: return VK_FORMAT_R8G8B8A8_SSCALED;
    case VK_FORMAT_R16G16_UINT: return VK_FORMAT_R16G16_USCALED;
    case VK_FORMAT_R16G16_SINT: return VK_FORMAT_R16G16_SSCALED;
    case VK_FORMAT_R16G16B16A16_UINT: return VK_FORMAT_R16G16B16A16_USCALED;
    case VK_FORMAT_R16G16B16A16_SINT: return VK_FORMAT_R16G16B16A16_SSCALED;
    // Used as vertex attributes by nothing else: R8G8_UINT stands for the
    // unsigned normalized 2_10_10_10, R8G8_SINT for the unsigned scaled one.
    case VK_FORMAT_R8G8_UINT: return VK_FORMAT_A2B10G10R10_UNORM_PACK32;
    case VK_FORMAT_R8G8_SINT: return VK_FORMAT_A2B10G10R10_USCALED_PACK32;
    default: return format;
  }
}

bool UsesBlendConstant(const VkPipelineColorBlendAttachmentState& attachment) {
  auto constant = [](VkBlendFactor f) {
    return f == VK_BLEND_FACTOR_CONSTANT_COLOR || f == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR ||
           f == VK_BLEND_FACTOR_CONSTANT_ALPHA || f == VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_ALPHA;
  };
  return attachment.blendEnable &&
         (constant(attachment.srcColorBlendFactor) || constant(attachment.dstColorBlendFactor) ||
          constant(attachment.srcAlphaBlendFactor) || constant(attachment.dstAlphaBlendFactor));
}

VKAPI_ATTR VkResult VKAPI_CALL LayerCreateDevice(VkPhysicalDevice physical, const VkDeviceCreateInfo* info,
                                                 const VkAllocationCallbacks* allocator, VkDevice* device) {
  VkDeviceCreateInfo edited = *info;
  std::vector<const char*> extensions(info->ppEnabledExtensionNames,
                                      info->ppEnabledExtensionNames + info->enabledExtensionCount);
  VkPhysicalDevicePipelineCreationCacheControlFeatures control{
      VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES};
  uint32_t count = 0;
  vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> available(count);
  vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, available.data());
  const auto named = [](const char* a, const char* b) { return std::strcmp(a, b) == 0; };
  const auto has = [&](const char* name) {
    return std::any_of(available.begin(), available.end(),
                       [&](const VkExtensionProperties& e) { return named(e.extensionName, name); });
  };
  const auto requested = [&](const char* name) {
    return std::any_of(extensions.begin(), extensions.end(), [&](const char* e) { return named(e, name); });
  };
  void* chain = const_cast<void*>(info->pNext);
  bool control_wanted = false;
  if (has(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME) &&
      !requested(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME)) {
    VkPhysicalDevicePipelineCreationCacheControlFeatures supported{
        VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_CREATION_CACHE_CONTROL_FEATURES};
    VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
    features.pNext = &supported;
    vkGetPhysicalDeviceFeatures2(physical, &features);
    if (supported.pipelineCreationCacheControl) {
      control.pipelineCreationCacheControl = VK_TRUE;
      control.pNext = chain;
      chain = &control;
      extensions.push_back(VK_EXT_PIPELINE_CREATION_CACHE_CONTROL_EXTENSION_NAME);
      control_wanted = true;
    }
  }
  if (control_wanted) {
    edited.pNext = chain;
    edited.enabledExtensionCount = uint32_t(extensions.size());
    edited.ppEnabledExtensionNames = extensions.data();
  }
  // What the device makes of the vertex formats the renderer would use, and which driver it is.
  {
    bool scaled = true;
    for (const VkFormat format :
         {VK_FORMAT_R8G8B8A8_USCALED, VK_FORMAT_R8G8B8A8_SSCALED, VK_FORMAT_R16G16_USCALED, VK_FORMAT_R16G16_SSCALED,
          VK_FORMAT_R16G16B16A16_USCALED, VK_FORMAT_R16G16B16A16_SSCALED, VK_FORMAT_A2B10G10R10_USCALED_PACK32}) {
      VkFormatProperties properties{};
      vkGetPhysicalDeviceFormatProperties(physical, format, &properties);
      scaled = scaled && (properties.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) != 0;
    }
    layer.scaled_vertex.store(scaled, std::memory_order_relaxed);
    VkPhysicalDeviceFeatures features{};
    vkGetPhysicalDeviceFeatures(physical, &features);
    layer.lower_int64.store(!features.shaderInt64, std::memory_order_relaxed);
    layer.no_clip_distance.store(!features.shaderClipDistance, std::memory_order_relaxed);
    VkPhysicalDeviceDriverProperties driver{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES};
    VkPhysicalDeviceProperties2 properties{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2};
    properties.pNext = &driver;
    vkGetPhysicalDeviceProperties2(physical, &properties);
    layer.cache_tag =
        driver.driverID == VK_DRIVER_ID_MESA_TURNIP ? std::string() : std::format("-drv{}", uint32_t(driver.driverID));
    // std::format formats fixed char[N] arrays for their full size including trailing NULs; pass as const char*.
    const char* device_name = properties.properties.deviceName;
    const char* driver_name = driver.driverName;
    const char* driver_info = driver.driverInfo;
    {
      std::lock_guard lock(layer.driver_text_mutex);
      layer.driver_text = std::format("{}\n{} {}\nVulkan {}.{}.{}", device_name, driver_name, driver_info,
                                      VK_API_VERSION_MAJOR(properties.properties.apiVersion),
                                      VK_API_VERSION_MINOR(properties.properties.apiVersion),
                                      VK_API_VERSION_PATCH(properties.properties.apiVersion));
    }
    layer.qualcomm.store(driver.driverID == VK_DRIVER_ID_QUALCOMM_PROPRIETARY, std::memory_order_relaxed);
    layer.arm.store(driver.driverID == VK_DRIVER_ID_ARM_PROPRIETARY, std::memory_order_relaxed);
    layer.turnip.store(driver.driverID == VK_DRIVER_ID_MESA_TURNIP, std::memory_order_relaxed);
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume Vulkan driver {} ({}, {}): scaled vertex formats {}; 64-bit integers in shaders {}",
                uint32_t(driver.driverID), driver_name, driver_info,
                scaled ? "taken by the device" : "missing, the vertex modules get integer inputs",
                features.shaderInt64 ? "available" : "missing, addresses become pairs of 32-bit integers");
  }
  const VkResult result = layer.create_device(physical, &edited, allocator, device);
  layer.cache_control = result == VK_SUCCESS && control_wanted;
  return result;
}

VKAPI_ATTR VkResult VKAPI_CALL LayerCreateGraphicsPipelines(VkDevice device, VkPipelineCache, uint32_t count,
                                                            const VkGraphicsPipelineCreateInfo* infos,
                                                            const VkAllocationCallbacks* allocator,
                                                            VkPipeline* pipelines) {
  // Copies of the descriptions that change; what they point to is kept here
  // until the pipelines exist.
  struct Edited {
    VkPipelineDynamicStateCreateInfo dynamic;
    std::vector<VkDynamicState> states;
    VkPipelineVertexInputStateCreateInfo vertex;
    std::vector<VkVertexInputAttributeDescription> attributes;
    std::vector<VkPipelineShaderStageCreateInfo> stages;
  };
  thread_local std::vector<Edited> edited;
  thread_local std::vector<VkGraphicsPipelineCreateInfo> list;
  edited.assign(count, Edited{});
  list.assign(infos, infos + count);
  for (uint32_t i = 0; i < count; ++i) {
    Edited& e = edited[i];
    VkGraphicsPipelineCreateInfo& info = list[i];
    if (info.pDynamicState) {
      e.states.assign(info.pDynamicState->pDynamicStates,
                      info.pDynamicState->pDynamicStates + info.pDynamicState->dynamicStateCount);
      bool changed = false;
      if (info.pDepthStencilState && info.pDepthStencilState->stencilTestEnable) {
        e.states.push_back(VK_DYNAMIC_STATE_STENCIL_REFERENCE);
        e.states.push_back(VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK);
        e.states.push_back(VK_DYNAMIC_STATE_STENCIL_WRITE_MASK);
        changed = true;
      }
      if (info.pColorBlendState) {
        const auto* blend = info.pColorBlendState;
        for (uint32_t a = 0; a < blend->attachmentCount; ++a) {
          if (UsesBlendConstant(blend->pAttachments[a])) {
            e.states.push_back(VK_DYNAMIC_STATE_BLEND_CONSTANTS);
            changed = true;
            break;
          }
        }
      }
      if (changed) {
        e.dynamic = *info.pDynamicState;
        e.dynamic.dynamicStateCount = uint32_t(e.states.size());
        e.dynamic.pDynamicStates = e.states.data();
        info.pDynamicState = &e.dynamic;
      }
    }
    if (info.pVertexInputState) {
      const auto* vertex = info.pVertexInputState;
      bool rewrite = false;
      for (uint32_t a = 0; a < vertex->vertexAttributeDescriptionCount; ++a) {
        rewrite |= LayerVertexFormat(vertex->pVertexAttributeDescriptions[a].format) !=
                   vertex->pVertexAttributeDescriptions[a].format;
      }
      if (rewrite) {
        e.attributes.assign(vertex->pVertexAttributeDescriptions,
                            vertex->pVertexAttributeDescriptions + vertex->vertexAttributeDescriptionCount);
        for (auto& attribute : e.attributes) attribute.format = LayerVertexFormat(attribute.format);
        e.vertex = *vertex;
        e.vertex.pVertexAttributeDescriptions = e.attributes.data();
        info.pVertexInputState = &e.vertex;
      }
    }
    // A device without the scaled formats: the vertex module in the form whose inputs are the integers these
    // attributes are. One the backend flagged (specialization constant 2, g_IntInputs: the shader reads its
    // bits with asint) keeps its bits; the others are converted to the numbers a scaled format would have given.
    if (!layer.scaled_vertex.load(std::memory_order_relaxed) && info.pVertexInputState && info.pStages) {
      uint32_t vertex_stage = UINT32_MAX;
      for (uint32_t s = 0; s < info.stageCount; ++s) {
        if (info.pStages[s].stage == VK_SHADER_STAGE_VERTEX_BIT) vertex_stage = s;
      }
      if (vertex_stage != UINT32_MAX) {
        const VkPipelineShaderStageCreateInfo& stage = info.pStages[vertex_stage];
        uint32_t read_as_bits = 0;
        if (const VkSpecializationInfo* spec = stage.pSpecializationInfo) {
          for (uint32_t c = 0; c < spec->mapEntryCount; ++c) {
            const VkSpecializationMapEntry& entry = spec->pMapEntries[c];
            if (entry.constantID == 2 && entry.size == sizeof(uint32_t) && entry.offset + entry.size <= spec->dataSize) {
              std::memcpy(&read_as_bits, static_cast<const uint8_t*>(spec->pData) + entry.offset, sizeof(uint32_t));
            }
          }
        }
        uint8_t kinds[32] = {};
        bool any = false;
        const auto* vertex = info.pVertexInputState;
        for (uint32_t a = 0; a < vertex->vertexAttributeDescriptionCount; ++a) {
          const VkVertexInputAttributeDescription& attribute = vertex->pVertexAttributeDescriptions[a];
          const uint32_t integer = IntegerVertexFormat(attribute.format);
          if (!integer || attribute.location >= 32) continue;
          const bool bits = (read_as_bits >> attribute.location) & 1;
          kinds[attribute.location] = integer == 1 ? (bits ? spirv::kInputSignedBits : spirv::kInputSignedNumber)
                                                   : (bits ? spirv::kInputUnsignedBits : spirv::kInputUnsignedNumber);
          any = true;
        }
        if (any) {
          if (const VkShaderModule typed = TypedVertexModule(device, stage.module, kinds); typed != VK_NULL_HANDLE) {
            e.stages.assign(info.pStages, info.pStages + info.stageCount);
            e.stages[vertex_stage].module = typed;
            info.pStages = e.stages.data();
          }
        }
      }
    }
  }
  return CreatePipelines(device, count, list.data(), allocator, pipelines, layer.create_graphics);
}

VKAPI_ATTR VkResult VKAPI_CALL LayerCreateComputePipelines(VkDevice device, VkPipelineCache, uint32_t count,
                                                           const VkComputePipelineCreateInfo* infos,
                                                           const VkAllocationCallbacks* allocator,
                                                           VkPipeline* pipelines) {
  return CreatePipelines(device, count, infos, allocator, pipelines, layer.create_compute);
}

// Plume's render passes declare no dependency on what came before them, so the implicit one applies: it waits
// for nothing. A pass that loads a depth or colour attachment an earlier pass wrote, with no barrier between them
// (Targets::Transition makes none when the layout stays, and patches.cpp ends a pass for its compute work in the
// middle of the scene), may then read it before those writes land. A tiler that overlaps passes does (the Mali-G68:
// the water's pass loaded the scene's depth before the terrain's pass had stored it, so the water came out in
// front, some frames and not others). Each pass now waits for the earlier attachment writes before its own
// fragment work; the vertex and tiling work of the pass still overlaps the one before. Pipelines are made with
// these same passes, so they stay compatible with the framebuffers'.
VkSubpassDependency AttachmentWritesDependency() {
  VkSubpassDependency dependency{};
  dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
  dependency.dstSubpass = 0;
  dependency.srcStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependency.dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependency.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  dependency.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
                             VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  return dependency;
}

// The same writes ordered within the pass, by region: a self-dependency, which lets a pipeline barrier be
// recorded between two draws of the pass without ending it (AttachmentWritesBarrier).
VkSubpassDependency AttachmentWritesSelfDependency() {
  VkSubpassDependency dependency = AttachmentWritesDependency();
  dependency.srcSubpass = 0;
  dependency.dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;
  return dependency;
}

VKAPI_ATTR VkResult VKAPI_CALL LayerCreateRenderPass(VkDevice device, const VkRenderPassCreateInfo* info,
                                                     const VkAllocationCallbacks* allocator, VkRenderPass* pass) {
  if (info->dependencyCount != 0 || info->subpassCount == 0) return layer.create_render_pass(device, info, allocator, pass);
  // The self-dependency only where the barrier is recorded (Recorder::EmitDraw, Turnip).
  const VkSubpassDependency dependencies[2] = {AttachmentWritesDependency(), AttachmentWritesSelfDependency()};
  VkRenderPassCreateInfo edited = *info;
  edited.dependencyCount = layer.turnip.load(std::memory_order_relaxed) && info->subpassCount == 1 ? 2 : 1;
  edited.pDependencies = dependencies;
  return layer.create_render_pass(device, &edited, allocator, pass);
}

void AttachmentWritesBarrier(VkCommandBuffer command_buffer) {
  const VkSubpassDependency dependency = AttachmentWritesSelfDependency();
  VkMemoryBarrier barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER};
  barrier.srcAccessMask = dependency.srcAccessMask;
  barrier.dstAccessMask = dependency.dstAccessMask;
  vkCmdPipelineBarrier(command_buffer, dependency.srcStageMask, dependency.dstStageMask, dependency.dependencyFlags, 1,
                       &barrier, 0, nullptr, 0, nullptr);
}

VKAPI_ATTR VkResult VKAPI_CALL LayerCreateBuffer(VkDevice device, const VkBufferCreateInfo* info,
                                                 const VkAllocationCallbacks* allocator, VkBuffer* buffer) {
  if (!(info->usage & VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
    return layer.create_buffer(device, info, allocator, buffer);
  }
  VkBufferCreateInfo edited = *info;
  edited.usage |= VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
  if (layer.buffer_address.load(std::memory_order_relaxed)) {
    edited.usage |= VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
  }
  return layer.create_buffer(device, &edited, allocator, buffer);
}

// A device that samples ETC2 but not BC (PlumeBcAsEtc2): the BC formats Plume makes images and views of hold
// the ETC2/EAC blocks of the same size the textures were transcoded to (etc2_transcode.h).
VkFormat EtcFormatOfBc(VkFormat format) {
  if (!layer.bc_as_etc2.load(std::memory_order_relaxed)) return format;
  switch (format) {
    case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: return VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK;
    case VK_FORMAT_BC1_RGB_UNORM_BLOCK: return VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK;
    case VK_FORMAT_BC2_UNORM_BLOCK:
    case VK_FORMAT_BC3_UNORM_BLOCK: return VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK;
    case VK_FORMAT_BC4_UNORM_BLOCK: return VK_FORMAT_EAC_R11_UNORM_BLOCK;
    case VK_FORMAT_BC5_UNORM_BLOCK: return VK_FORMAT_EAC_R11G11_UNORM_BLOCK;
    default: return format;
  }
}

VKAPI_ATTR VkResult VKAPI_CALL LayerCreateImage(VkDevice device, const VkImageCreateInfo* info,
                                                const VkAllocationCallbacks* allocator, VkImage* image) {
  const VkFormat format = EtcFormatOfBc(info->format);
  if (format == info->format) return layer.create_image(device, info, allocator, image);
  VkImageCreateInfo edited = *info;
  edited.format = format;
  return layer.create_image(device, &edited, allocator, image);
}

VKAPI_ATTR VkResult VKAPI_CALL LayerCreateImageView(VkDevice device, const VkImageViewCreateInfo* info,
                                                    const VkAllocationCallbacks* allocator, VkImageView* view) {
  const VkFormat format = EtcFormatOfBc(info->format);
  if (format == info->format) return layer.create_image_view(device, info, allocator, view);
  VkImageViewCreateInfo edited = *info;
  edited.format = format;
  return layer.create_image_view(device, &edited, allocator, view);
}

VKAPI_ATTR VkResult VKAPI_CALL LayerQueueSubmit(VkQueue queue, uint32_t count, const VkSubmitInfo* submits,
                                                VkFence fence) {
  // Plume makes every submit wait for its semaphores at COLOR_ATTACHMENT_OUTPUT.
  // The native present uploads through TRANSFER before it touches the colour
  // output, and a wait that late does not protect those writes: wait for
  // everything.
  thread_local std::vector<VkSubmitInfo> edited;
  thread_local std::vector<VkPipelineStageFlags> stages;
  edited.assign(submits, submits + count);
  uint32_t most = 0;
  for (const VkSubmitInfo& submit : edited) most = std::max(most, submit.waitSemaphoreCount);
  stages.assign(most, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT);
  for (VkSubmitInfo& submit : edited) {
    if (submit.waitSemaphoreCount) submit.pWaitDstStageMask = stages.data();
  }
  const VkResult result = layer.queue_submit(queue, count, edited.data(), fence);
  if (result == VK_ERROR_DEVICE_LOST) layer.device_lost.store(true);
  return result;
}

// Plume asks for a swapchain of the window's size that the compositor turns. What the renderer planned instead
// (SwapchainPlan): images of the frame's size in the surface's shape, which the compositor scales, and already
// turned the way the surface is, which leaves it nothing to turn.
VKAPI_ATTR VkResult VKAPI_CALL LayerCreateSwapchain(VkDevice device, const VkSwapchainCreateInfoKHR* info,
                                                    const VkAllocationCallbacks* allocator,
                                                    VkSwapchainKHR* swapchain) {
  SwapchainPlan& plan = swapchain_plan;
  VkSwapchainCreateInfoKHR edited = *info;
  VkSurfaceTransformFlagBitsKHR current = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  if (plan.surface_w && plan.surface_h) {
    uint32_t w = plan.surface_w, h = plan.surface_h;
    if (plan.frame_w && plan.frame_h) {
      // The frame is letterboxed into the surface's shape; the images are made smaller until it fills them
      // one texel to one, never larger than the surface.
      if (uint64_t(w) * plan.frame_h <= uint64_t(h) * plan.frame_w) {
        if (w > plan.frame_w) {
          h = uint32_t((uint64_t(h) * plan.frame_w + w / 2) / w);
          w = plan.frame_w;
        }
      } else if (h > plan.frame_h) {
        w = uint32_t((uint64_t(w) * plan.frame_h + h / 2) / h);
        h = plan.frame_h;
      }
    }
    VkSurfaceCapabilitiesKHR caps{};
    const bool known = plan.physical != VK_NULL_HANDLE &&
                       vkGetPhysicalDeviceSurfaceCapabilitiesKHR(plan.physical, info->surface, &caps) == VK_SUCCESS;
    VkSurfaceTransformFlagBitsKHR transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    if (known) current = caps.currentTransform;
    if (plan.prerotate && known && (caps.supportedTransforms & caps.currentTransform)) {
      switch (caps.currentTransform) {
        case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:
        case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:
          std::swap(w, h);
          transform = caps.currentTransform;
          break;
        case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:
          transform = caps.currentTransform;
          break;
        default:
          break;  // identity, or a mirrored one the pass does not draw: left to the compositor
      }
    }
    if (known) {
      w = std::clamp(w, caps.minImageExtent.width, std::max(caps.minImageExtent.width, caps.maxImageExtent.width));
      h = std::clamp(h, caps.minImageExtent.height, std::max(caps.minImageExtent.height, caps.maxImageExtent.height));
    }
    edited.imageExtent = {std::max(w, 1u), std::max(h, 1u)};
    edited.preTransform = transform;
  }
  VkResult result = layer.create_swapchain(device, &edited, allocator, swapchain);
  if (result != VK_SUCCESS && (edited.imageExtent.width != info->imageExtent.width ||
                               edited.imageExtent.height != info->imageExtent.height ||
                               edited.preTransform != info->preTransform)) {
    // The driver would not make it as planned: as Plume asked, then, which is what it always made.
    REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume swapchain {}x{} with pre-transform {} refused ({}); made as the window is instead",
                edited.imageExtent.width, edited.imageExtent.height, TransformName(edited.preTransform), int(result));
    edited = *info;
    result = layer.create_swapchain(device, &edited, allocator, swapchain);
  }
  if (result == VK_SUCCESS) {
    plan.extent = edited.imageExtent;
    plan.transform = edited.preTransform;
    plan.current = current;
    plan.format = edited.imageFormat;
  }
  return result;
}

VKAPI_ATTR VkResult VKAPI_CALL LayerWaitForFences(VkDevice device, uint32_t count, const VkFence* fences,
                                                  VkBool32 wait_all, uint64_t timeout) {
  const VkResult result = layer.wait_for_fences(device, count, fences, wait_all, timeout);
  if (result == VK_ERROR_DEVICE_LOST) layer.device_lost.store(true);
  return result;
}

}  // namespace

void InstallVulkanLayer() {
  if (layer.installed) return;
  layer.installed = true;
  layer.create_device = vkCreateDevice;
  layer.create_graphics = vkCreateGraphicsPipelines;
  layer.create_compute = vkCreateComputePipelines;
  layer.create_buffer = vkCreateBuffer;
  layer.create_image = vkCreateImage;
  layer.create_image_view = vkCreateImageView;
  vkCreateImage = LayerCreateImage;
  vkCreateImageView = LayerCreateImageView;
  layer.create_shader_module = vkCreateShaderModule;
  layer.destroy_shader_module = vkDestroyShaderModule;
  layer.queue_submit = vkQueueSubmit;
  layer.wait_for_fences = vkWaitForFences;
  if (vkCreateSwapchainKHR) {
    layer.create_swapchain = vkCreateSwapchainKHR;
    vkCreateSwapchainKHR = LayerCreateSwapchain;
  }
  vkCreateDevice = LayerCreateDevice;
  vkCreateGraphicsPipelines = LayerCreateGraphicsPipelines;
  vkCreateComputePipelines = LayerCreateComputePipelines;
  vkCreateBuffer = LayerCreateBuffer;
  vkCreateShaderModule = LayerCreateShaderModule;
  vkDestroyShaderModule = LayerDestroyShaderModule;
  vkQueueSubmit = LayerQueueSubmit;
  vkWaitForFences = LayerWaitForFences;
  layer.create_render_pass = vkCreateRenderPass;
  vkCreateRenderPass = LayerCreateRenderPass;
}

void VulkanLayerDeviceCreated(bool buffer_device_address) {
  layer.buffer_address.store(buffer_device_address);
}

bool PlumeDeviceLost() { return layer.device_lost.load(); }


}  // namespace renut
