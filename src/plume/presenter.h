#pragma once
// How a frame reaches the screen: the Android surface and its swapchain, the pass that draws the frame onto a
// swapchain image, and the thread that presents it. PlumeRenderer (plume_renderer.h) owns the device and the
// frames' queue, submits each frame there and then hands the picture it left here (Show).
//
// The frame's submission waits for nothing of the swapchain's: only the pass's own, queued after it, waits for
// the image it draws into. So the GPU starts a frame as soon as it is submitted, not once the compositor has
// given an image back.
//
// The present is made on a thread of its own ("PlumePresent"). ARM's driver on the Mali-G68 waits in
// vkQueuePresentKHR, on the CPU, until the frame it is given has finished on the GPU: 25 ms of a 56 ms frame on
// the A14m (0.4 ms on the S26). Made on the command list thread, that wait kept it from recording the next frame.
// The swapchain is made on a queue of its own where the device's family has a second one, so the presents hold
// another queue's lock than the frames' submissions.
//
// Every use of the swapchain (acquire, present, resize, replacement) is made under one lock, which Vulkan asks
// for: a present still waiting is made (or, for a dead surface, dropped) before the swapchain is used again.
#include "plume_renderer.h"
#include "plume_vulkan.h"

#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace renut {

// What the layer's vkCreateSwapchainKHR (plume_renderer.cpp) makes of the swapchain Plume asks for. Plume asks
// for the window's size and no pre-transform; the presenter says here, before each resize, what the surface is
// and what it wants.
struct SwapchainPlan {
  // Asked (zero sizes leave Plume's request as it is):
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  uint32_t surface_w = 0, surface_h = 0;  // the surface, as the window is held
  uint32_t frame_w = 0, frame_h = 0;      // the frame the swapchain is made to fit (0: the surface's own size)
  bool prerotate = false;
  // Made:
  VkExtent2D extent{};  // of the images, turned with them
  VkSurfaceTransformFlagBitsKHR transform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;  // the preTransform given
  VkSurfaceTransformFlagBitsKHR current = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;    // the surface's, as it was then
  VkFormat format = VK_FORMAT_UNDEFINED;
};
extern SwapchainPlan swapchain_plan;

const char* TransformName(VkSurfaceTransformFlagBitsKHR transform);

class Presenter {
 public:
  // The driver's own entry points, which the pass's modules, pipeline and views are made with: the layer's are
  // for the game's.
  struct DriverEntries {
    PFN_vkCreateShaderModule create_shader_module;
    PFN_vkDestroyShaderModule destroy_shader_module;
    PFN_vkCreateGraphicsPipelines create_graphics_pipelines;
    PFN_vkCreateImageView create_image_view;
  };

  // Makes the swapchain on `window` and starts the present thread; throws std::runtime_error with the reason.
  // `queue` is the frames' queue, which each frame's pass is submitted to after the frame.
  Presenter(plume::RenderDevice* device, VkInstance instance, plume::RenderCommandQueue* queue, PlumeWindow* window,
            const DriverEntries& driver);
  ~Presenter();

  // Whether the frame is sampled by the pass (renut_plume_present_pass) instead of blitted: the layout Show's
  // `source` is to be left in (SHADER_READ, COPY_SOURCE otherwise). Fixed once made.
  bool Samples() const { return samples_; }
  void SetClearColor(float r, float g, float b, float a);
  uint64_t Frames() const { return frames_.load(); }

  // Shows `source` (width x height of it; null: the last clear colour) as the frame submitted to the queue just
  // before left it: acquires an image, draws the frame onto it, submits that and leaves its present to the
  // present thread. `set` (the frame's slot) picks the resources the pass uses, which stay in use until
  // WaitForSet(set). Returns once the work is queued.
  void Show(plume::RenderTexture* source, uint32_t width, uint32_t height, uint32_t set);
  void WaitForSet(uint32_t set);

  // A new surface after the old one died: the swapchain is made again on it. The present still waiting, if
  // any, is dropped.
  bool AttachWindow(PlumeWindow* window);
  // What Java's SurfaceView last said about a surface's size (PlumeRenderer::SetSurfaceSize).
  static void SetSurfaceSize(PlumeWindow* window, uint32_t width, uint32_t height);

 private:
  // The render pass that shows a frame: raw Vulkan, as Plume's passes always load what the image held and a
  // swapchain image is all written here.
  struct Pass {
    bool ready = false;
    VkDevice device = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkRenderPass pass = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    VkDescriptorPool pool = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kPlumeFramesInFlight> sets{};
    // A view and a framebuffer per swapchain image, made at its first present and dropped with the swapchain.
    struct Image {
      VkImage image = VK_NULL_HANDLE;
      VkImageView view = VK_NULL_HANDLE;
      VkFramebuffer framebuffer = VK_NULL_HANDLE;
    };
    std::vector<Image> images;

    bool Create(VkDevice device, VkFormat format, const DriverEntries& driver);
    void DropImages();
    void Destroy();
    const Image* ImageFor(VkImage image, VkFormat image_format, VkExtent2D extent, const DriverEntries& driver);
  };
  // What each frame in flight's pass uses; its fence guards all of it.
  struct Set {
    std::unique_ptr<plume::RenderCommandList> commands;
    std::unique_ptr<plume::RenderCommandFence> fence;
    std::unique_ptr<plume::RenderCommandSemaphore> acquire;
    bool pending = false;
  };
  // A present the present thread is to make.
  struct Job {
    plume::RenderSwapChain* swap = nullptr;
    uint32_t index = 0;
    plume::RenderCommandSemaphore* wait = nullptr;
  };

  // Under swap_mutex_ from here on.
  void MakeSwapchain();
  bool ResizeSwapchain();
  void FollowPresentMode();
  void FollowSurfaceSize();
  void FollowFrameSize(plume::RenderTexture* source, uint32_t width, uint32_t height);
  void Record(Set& set, uint32_t set_index, plume::RenderTexture* target, plume::RenderTexture* source,
              uint32_t width, uint32_t height);
  void LogSurface(const char* when);
  // Makes the present still waiting, if any, on this thread, then waits for every set: what the presentation
  // engine and the GPU still hold of the swapchain is done with.
  void Quiesce();
  void WaitForAllSets();

  // The present thread.
  void Post(uint32_t index, plume::RenderCommandSemaphore* wait);
  bool Take(Job& job);
  void Flush();
  void Drop();
  void Run();

  plume::RenderDevice* device_;
  VkDevice vk_;
  VkPhysicalDevice physical_;
  plume::RenderCommandQueue* queue_;
  std::unique_ptr<plume::RenderCommandQueue> present_queue_;
  DriverEntries driver_;
  PlumeWindow* window_ = nullptr;
  plume::RenderFormat format_ = plume::RenderFormat::UNKNOWN;

  std::mutex swap_mutex_;
  std::unique_ptr<plume::RenderSwapChain> swap_;
  std::vector<std::unique_ptr<plume::RenderCommandSemaphore>> release_;  // one per image
  std::array<Set, kPlumeFramesInFlight> sets_;
  Pass pass_;
  // renut_plume_present_*: as read at start.
  bool fit_ = false, prerotate_ = false, samples_ = false;
  // The swapchain's images as the layer made them (SwapchainPlan), which is not what Plume believes when the
  // swapchain is fitted to the frame or turned.
  VkExtent2D extent_{};
  VkSurfaceTransformFlagBitsKHR transform_ = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  VkSurfaceTransformFlagBitsKHR surface_transform_ = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  // The surface's size as the window is held: the window's own when it was attached, then what Java reports.
  uint32_t surface_w_ = 0, surface_h_ = 0;
  // The frame the swapchain is fitted to, and the other size the last frames showed (the swapchain follows once
  // it has been shown for a while: the internal resolution option).
  uint32_t fit_w_ = 1280, fit_h_ = 720;
  uint32_t fit_next_w_ = 0, fit_next_h_ = 0, fit_count_ = 0;
  // A present mode the driver would not make a swapchain with, not asked again.
  VkPresentModeKHR refused_mode_ = VK_PRESENT_MODE_MAX_ENUM_KHR;
  // FollowSurfaceSize: the last surface size it acted on, presents since the last check of the surface's own
  // extent, and the last mismatch it logged (logged once each).
  uint64_t size_serial_ = 0;
  uint32_t presents_since_check_ = 0;
  uint32_t logged_extent_w_ = 0, logged_extent_h_ = 0;
  // The letterboxed rectangle of the last frame, logged when it changes.
  int32_t shown_rect_[4] = {-1, -1, -1, -1};

  std::mutex color_mutex_;
  std::array<float, 4> clear_color_{0.f, 0.f, 0.f, 1.f};
  std::atomic<uint64_t> frames_{0};

  std::mutex job_mutex_;  // after swap_mutex_, never before it
  std::condition_variable job_cv_;
  Job job_;
  bool job_pending_ = false;
  bool stop_ = false;
  std::thread thread_;
};

}  // namespace renut
