// How a frame reaches the screen (presenter.h).
#include "presenter.h"

#include "frame_pacing.h"
#include "platform/log.h"
#include "platform/settings.h"
#include "plume/shaders/host_shaders.h"

#include <pthread.h>

#include <algorithm>
#include <stdexcept>

namespace renut {
using namespace plume;

SwapchainPlan swapchain_plan;

const char* TransformName(VkSurfaceTransformFlagBitsKHR transform) {
  switch (transform) {
    case VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR: return "identity";
    case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR: return "rotate 90";
    case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR: return "rotate 180";
    case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR: return "rotate 270";
    case VK_SURFACE_TRANSFORM_HORIZONTAL_MIRROR_BIT_KHR: return "mirror";
    case VK_SURFACE_TRANSFORM_INHERIT_BIT_KHR: return "inherit";
    default: return "mirror+rotate";
  }
}

namespace {
void Require(bool ok, const char* message) {
  if (!ok) throw std::runtime_error(message);
}

// What Java last said about a surface's size (Presenter::SetSurfaceSize). The window is only compared, never
// used: it may be gone by the time a frame reads this.
struct SurfaceSize {
  std::mutex mutex;
  const PlumeWindow* window = nullptr;
  uint32_t width = 0, height = 0;
  uint64_t serial = 0;
};
SurfaceSize surface_size;

// The constants of present.vert / present.frag.
struct PresentConstants {
  float turn[4];
  float extent[2];
  float uv_scale[2];
  float uv_limit[2];
};
}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// The pass

bool Presenter::Pass::Create(VkDevice vk, VkFormat image_format, const DriverEntries& driver) {
  device = vk;
  format = image_format;
  VkAttachmentDescription attachment{};
  attachment.format = format;
  attachment.samples = VK_SAMPLE_COUNT_1_BIT;
  attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
  attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
  attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
  attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
  attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  attachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
  VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  VkSubpassDescription subpass{};
  subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
  subpass.colorAttachmentCount = 1;
  subpass.pColorAttachments = &color;
  // The image is acquired by the time the submission's semaphore wait ends, which the layer puts at every stage
  // (LayerQueueSubmit); the frame's texture was written by the submission before this one.
  VkSubpassDependency dependency{};
  dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
  dependency.dstSubpass = 0;
  dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  dependency.srcAccessMask = 0;
  dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  VkRenderPassCreateInfo pass_info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
  pass_info.attachmentCount = 1;
  pass_info.pAttachments = &attachment;
  pass_info.subpassCount = 1;
  pass_info.pSubpasses = &subpass;
  pass_info.dependencyCount = 1;
  pass_info.pDependencies = &dependency;
  if (vkCreateRenderPass(device, &pass_info, nullptr, &pass) != VK_SUCCESS) return false;

  VkSamplerCreateInfo sampler_info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
  sampler_info.magFilter = VK_FILTER_LINEAR;
  sampler_info.minFilter = VK_FILTER_LINEAR;
  sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  sampler_info.maxAnisotropy = 1.0f;
  if (vkCreateSampler(device, &sampler_info, nullptr, &sampler) != VK_SUCCESS) return false;

  VkDescriptorSetLayoutBinding binding{};
  binding.binding = 0;
  binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  binding.descriptorCount = 1;
  binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutCreateInfo set_info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  set_info.bindingCount = 1;
  set_info.pBindings = &binding;
  if (vkCreateDescriptorSetLayout(device, &set_info, nullptr, &set_layout) != VK_SUCCESS) return false;
  VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PresentConstants)};
  VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  layout_info.setLayoutCount = 1;
  layout_info.pSetLayouts = &set_layout;
  layout_info.pushConstantRangeCount = 1;
  layout_info.pPushConstantRanges = &range;
  if (vkCreatePipelineLayout(device, &layout_info, nullptr, &layout) != VK_SUCCESS) return false;

  VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kPlumeFramesInFlight};
  VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  pool_info.maxSets = kPlumeFramesInFlight;
  pool_info.poolSizeCount = 1;
  pool_info.pPoolSizes = &pool_size;
  if (vkCreateDescriptorPool(device, &pool_info, nullptr, &pool) != VK_SUCCESS) return false;
  std::array<VkDescriptorSetLayout, kPlumeFramesInFlight> layouts;
  layouts.fill(set_layout);
  VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  allocate.descriptorPool = pool;
  allocate.descriptorSetCount = kPlumeFramesInFlight;
  allocate.pSetLayouts = layouts.data();
  if (vkAllocateDescriptorSets(device, &allocate, sets.data()) != VK_SUCCESS) return false;

  VkShaderModule vertex = VK_NULL_HANDLE, fragment = VK_NULL_HANDLE;
  VkShaderModuleCreateInfo module_info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  module_info.codeSize = sizeof(k_present_vert);
  module_info.pCode = k_present_vert;
  bool ok = driver.create_shader_module(device, &module_info, nullptr, &vertex) == VK_SUCCESS;
  module_info.codeSize = sizeof(k_present_frag);
  module_info.pCode = k_present_frag;
  ok = ok && driver.create_shader_module(device, &module_info, nullptr, &fragment) == VK_SUCCESS;
  if (ok) {
    VkPipelineShaderStageCreateInfo stages[2] = {};
    stages[0].sType = stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertex;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragment;
    stages[0].pName = stages[1].pName = "main";
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    VkPipelineViewportStateCreateInfo viewport{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    raster.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &blend_attachment;
    const VkDynamicState dynamic_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamic_states;
    VkGraphicsPipelineCreateInfo pipeline_info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeline_info.stageCount = 2;
    pipeline_info.pStages = stages;
    pipeline_info.pVertexInputState = &input;
    pipeline_info.pInputAssemblyState = &assembly;
    pipeline_info.pViewportState = &viewport;
    pipeline_info.pRasterizationState = &raster;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pColorBlendState = &blend;
    pipeline_info.pDynamicState = &dynamic;
    pipeline_info.layout = layout;
    pipeline_info.renderPass = pass;
    ok = driver.create_graphics_pipelines(device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline) ==
             VK_SUCCESS &&
         pipeline != VK_NULL_HANDLE;
  }
  if (vertex != VK_NULL_HANDLE) driver.destroy_shader_module(device, vertex, nullptr);
  if (fragment != VK_NULL_HANDLE) driver.destroy_shader_module(device, fragment, nullptr);
  ready = ok;
  return ok;
}

void Presenter::Pass::DropImages() {
  for (Image& image : images) {
    if (image.framebuffer != VK_NULL_HANDLE) vkDestroyFramebuffer(device, image.framebuffer, nullptr);
    if (image.view != VK_NULL_HANDLE) vkDestroyImageView(device, image.view, nullptr);
  }
  images.clear();
}

void Presenter::Pass::Destroy() {
  ready = false;
  if (device == VK_NULL_HANDLE) return;
  DropImages();
  if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(device, pipeline, nullptr);
  if (pool != VK_NULL_HANDLE) vkDestroyDescriptorPool(device, pool, nullptr);
  if (layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(device, layout, nullptr);
  if (set_layout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device, set_layout, nullptr);
  if (sampler != VK_NULL_HANDLE) vkDestroySampler(device, sampler, nullptr);
  if (pass != VK_NULL_HANDLE) vkDestroyRenderPass(device, pass, nullptr);
  pipeline = VK_NULL_HANDLE;
  pool = VK_NULL_HANDLE;
  layout = VK_NULL_HANDLE;
  set_layout = VK_NULL_HANDLE;
  sampler = VK_NULL_HANDLE;
  pass = VK_NULL_HANDLE;
  device = VK_NULL_HANDLE;
}

const Presenter::Pass::Image* Presenter::Pass::ImageFor(VkImage image, VkFormat image_format, VkExtent2D extent,
                                                        const DriverEntries& driver) {
  for (const Image& known : images) {
    if (known.image == image) return &known;
  }
  if (!ready || image_format != format || !extent.width || !extent.height) return nullptr;
  Image made;
  made.image = image;
  VkImageViewCreateInfo view_info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  view_info.image = image;
  view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
  view_info.format = format;
  view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  if (driver.create_image_view(device, &view_info, nullptr, &made.view) != VK_SUCCESS) return nullptr;
  VkFramebufferCreateInfo framebuffer_info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
  framebuffer_info.renderPass = pass;
  framebuffer_info.attachmentCount = 1;
  framebuffer_info.pAttachments = &made.view;
  framebuffer_info.width = extent.width;
  framebuffer_info.height = extent.height;
  framebuffer_info.layers = 1;
  if (vkCreateFramebuffer(device, &framebuffer_info, nullptr, &made.framebuffer) != VK_SUCCESS) {
    vkDestroyImageView(device, made.view, nullptr);
    return nullptr;
  }
  images.push_back(made);
  return &images.back();
}

// ---------------------------------------------------------------------------------------------------------------
// Start and end

Presenter::Presenter(RenderDevice* device, VkInstance instance, RenderCommandQueue* queue, PlumeWindow* window,
                     const DriverEntries& driver)
    : device_(device),
      vk_(static_cast<VulkanDevice*>(device)->vk),
      physical_(static_cast<VulkanDevice*>(device)->physicalDevice),
      queue_(queue),
      driver_(driver),
      window_(window) {
  ANativeWindow_acquire(window_);
  try {
    present_queue_ = device_->createCommandQueue(RenderCommandListType::DIRECT);
    Require(bool(present_queue_), "Plume: fila indisponível.");
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume presents from a thread of its own, on {}",
                    static_cast<VulkanCommandQueue*>(present_queue_.get())->queue !=
                            static_cast<VulkanCommandQueue*>(queue_)->queue
                        ? "a queue of its own"
                        : "the frames' queue (the device has one)");
    // The Android surface reports RGBA8 on the tested devices; fall back to BGRA8.
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkAndroidSurfaceCreateInfoKHR info{VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR};
    info.window = window_;
    Require(vkCreateAndroidSurfaceKHR(instance, &info, nullptr, &surface) == VK_SUCCESS,
            "Plume: superfície indisponível.");
    uint32_t count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface, &count, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface, &count, formats.data());
    vkDestroySurfaceKHR(instance, surface, nullptr);
    for (auto f : formats) {
      if (f.format == VK_FORMAT_R8G8B8A8_UNORM) {
        format_ = RenderFormat::R8G8B8A8_UNORM;
        break;
      }
      if (f.format == VK_FORMAT_B8G8R8A8_UNORM) format_ = RenderFormat::B8G8R8A8_UNORM;
    }
    Require(format_ != RenderFormat::UNKNOWN, "Plume: superfície sem RGBA8/BGRA8.");
    // How frames reach the screen (renut_plume_present_*). Without the pass the frame is blitted, and a blit
    // cannot turn it: no pre-rotation then.
    const auto& settings = renut::GetSettings();
    if (settings.plume_present_pass.Get()) {
      const VkFormat image_format =
          format_ == RenderFormat::R8G8B8A8_UNORM ? VK_FORMAT_R8G8B8A8_UNORM : VK_FORMAT_B8G8R8A8_UNORM;
      if (!pass_.Create(vk_, image_format, driver_)) {
        REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume present pass not made; frames are blitted to the swapchain");
        pass_.Destroy();
      }
    }
    samples_ = pass_.ready;
    fit_ = settings.plume_present_fit.Get();
    prerotate_ = pass_.ready && settings.plume_present_prerotate.Get();
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume present: {}, swapchain {}, {}",
                    pass_.ready ? "one render pass" : "clear and blit",
                    fit_ ? "fitted to the frame" : "at the surface's size",
                    prerotate_ ? "turned as the surface is" : "turned by the compositor");
    for (Set& set : sets_) {
      set.commands = queue_->createCommandList();
      set.fence = device_->createCommandFence();
      set.acquire = device_->createCommandSemaphore();
      Require(set.commands && set.fence && set.acquire, "Plume: falha ao alocar a apresentação.");
    }
    surface_w_ = uint32_t(std::max(ANativeWindow_getWidth(window_), 0));
    surface_h_ = uint32_t(std::max(ANativeWindow_getHeight(window_), 0));
    MakeSwapchain();
    LogSurface("start");
  } catch (...) {
    pass_.Destroy();
    ANativeWindow_release(window_);
    throw;
  }
  thread_ = std::thread([this] { Run(); });
}

Presenter::~Presenter() {
  {
    std::lock_guard lock(job_mutex_);
    stop_ = true;
    job_pending_ = false;
  }
  job_cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  vkDeviceWaitIdle(vk_);
  release_.clear();
  pass_.Destroy();
  for (Set& set : sets_) set = {};
  swap_.reset();
  present_queue_.reset();
  if (window_) ANativeWindow_release(window_);
}

void Presenter::SetClearColor(float r, float g, float b, float a) {
  std::lock_guard lock(color_mutex_);
  clear_color_ = {r, g, b, a};
}

// ---------------------------------------------------------------------------------------------------------------
// The swapchain

void Presenter::MakeSwapchain() {
  swap_ = present_queue_->createSwapChain(RenderSwapChainDesc(window_, format_, 3));
  if (swap_) swap_->setVsyncEnabled(renut::GetSettings().plume_vsync.Get());
  Require(swap_ && ResizeSwapchain() && swap_->getTextureCount(), "Plume: swapchain inválida.");
}

// Every swapchain is made here: the layer is told what to make of Plume's request, the views and framebuffers
// of the old images go, and what was made is read back.
bool Presenter::ResizeSwapchain() {
  if (!swap_) return false;
  // The images the presents and passes in flight use go with the old swapchain.
  Quiesce();
  pass_.DropImages();
  // A frame was turned for a swapchain the pass can no longer draw into: the compositor turns them again.
  if (!pass_.ready) prerotate_ = false;
  SwapchainPlan& plan = swapchain_plan;
  const bool planned = (fit_ || prerotate_) && surface_w_ && surface_h_;
  plan.physical = physical_;
  plan.surface_w = planned ? surface_w_ : 0;
  plan.surface_h = planned ? surface_h_ : 0;
  plan.frame_w = fit_ ? fit_w_ : 0;
  plan.frame_h = fit_ ? fit_h_ : 0;
  plan.prerotate = prerotate_;
  plan.extent = {};
  // Plume sizes its request from the window, which answers the size its buffers were last given (the fitted
  // or turned one): it is given the surface's own again, so that what Plume calls the swapchain's size stays
  // the surface's (FollowSurfaceSize compares the two).
  if (planned && (uint32_t(ANativeWindow_getWidth(window_)) != surface_w_ ||
                  uint32_t(ANativeWindow_getHeight(window_)) != surface_h_)) {
    ANativeWindow_setBuffersGeometry(window_, int32_t(surface_w_), int32_t(surface_h_), 0);
  }
  const bool resized = swap_->resize();
  while (resized && release_.size() < swap_->getTextureCount()) {
    release_.push_back(device_->createCommandSemaphore());
  }
  if (resized && plan.extent.width && plan.extent.height) {
    extent_ = plan.extent;
    transform_ = plan.transform;
    surface_transform_ = plan.current;
  } else if (resized) {
    extent_ = {swap_->getWidth(), swap_->getHeight()};
    transform_ = surface_transform_ = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
  }
  shown_rect_[0] = -1;
  if (resized) {
    REXLOG_CAT_INFO(rex::log::renut,
                    "Renut: Plume swapchain images {}x{}, pre-transform {} (surface {}x{}, fitted to {}x{})",
                    extent_.width, extent_.height, TransformName(transform_), surface_w_, surface_h_, plan.frame_w,
                    plan.frame_h);
  }
  return resized;
}

// How the swapchain presents follows the frame-rate target, live. On the display's vertical sync (FIFO) every
// present waits for a refresh, so the refresh rate (120 Hz on the fast panels) was a ceiling no matter what the
// game or the pacer asked for. Above the sync ceiling, or unlimited, it queues nothing: Mailbox replaces a
// waiting frame with the newer one, and Immediate shows it at once where the driver has that and not Mailbox.
void Presenter::FollowPresentMode() {
  auto* chain = static_cast<VulkanSwapChain*>(swap_.get());
  VkPresentModeKHR want = VK_PRESENT_MODE_FIFO_KHR;
  if (!(pacing::PresentVsync() && renut::GetSettings().plume_vsync.Get())) {
    if (chain->mailboxPresentModeSupported) {
      want = VK_PRESENT_MODE_MAILBOX_KHR;
    } else if (chain->immediatePresentModeSupported) {
      want = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
  }
  if (chain->createdPresentMode == want || want == refused_mode_) return;
  chain->requiredPresentMode = want;
  if (ResizeSwapchain()) {
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume presents {} (target {} FPS)",
                    want == VK_PRESENT_MODE_FIFO_KHR      ? "on the vertical sync"
                    : want == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox"
                                                          : "immediate",
                    pacing::Target());
  } else {
    chain->requiredPresentMode = chain->createdPresentMode;
    refused_mode_ = want;
    REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume could not change the present mode; keeping the current one");
  }
}

// The swapchain is fitted to the frame's size; a frame of another size (the internal resolution option) is
// followed once it has been shown for half a second or so, not at the first one.
void Presenter::FollowFrameSize(RenderTexture* source, uint32_t width, uint32_t height) {
  if (!source || !width || !height || (width == fit_w_ && height == fit_h_)) {
    fit_count_ = 0;
    return;
  }
  if (width != fit_next_w_ || height != fit_next_h_) {
    fit_next_w_ = width;
    fit_next_h_ = height;
    fit_count_ = 0;
  }
  if (++fit_count_ < 30) return;
  REXLOG_CAT_INFO(rex::log::renut,
                  "Renut: Plume frames are {}x{} now (the swapchain was fitted to {}x{}): recreating it", width,
                  height, fit_w_, fit_h_);
  fit_w_ = width;
  fit_h_ = height;
  fit_count_ = 0;
  ResizeSwapchain();
}

void Presenter::SetSurfaceSize(PlumeWindow* window, uint32_t width, uint32_t height) {
  uint64_t serial;
  {
    std::lock_guard lock(surface_size.mutex);
    surface_size.window = window;
    surface_size.width = width;
    surface_size.height = height;
    serial = ++surface_size.serial;
  }
  REXLOG_CAT_INFO(rex::log::renut, "Renut: surface {} reports {}x{} ({}; window says {}x{}, report {})",
                  static_cast<const void*>(window), width, height, width >= height ? "landscape" : "portrait",
                  window ? ANativeWindow_getWidth(window) : -1, window ? ANativeWindow_getHeight(window) : -1, serial);
}

void Presenter::FollowSurfaceSize() {
  const PlumeWindow* window;
  uint32_t width, height;
  uint64_t serial;
  {
    std::lock_guard lock(surface_size.mutex);
    window = surface_size.window;
    width = surface_size.width;
    height = surface_size.height;
    serial = surface_size.serial;
  }
  if (serial != size_serial_) {
    size_serial_ = serial;
    presents_since_check_ = 0;
    if (window != window_) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume ignores a size for surface {} (it presents to {})",
                      static_cast<const void*>(window), static_cast<const void*>(window_));
    } else if (!width || !height) {
      REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume ignores an empty surface size {}x{}", width, height);
    } else if (width == swap_->getWidth() && height == swap_->getHeight() &&
               (!(fit_ || prerotate_) || (width == surface_w_ && height == surface_h_))) {
      surface_w_ = width;
      surface_h_ = height;
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume swapchain already {}x{}, as the surface (frame {})", width,
                      height, frames_.load());
    } else {
      REXLOG_CAT_WARN(rex::log::renut,
                      "Renut: Plume swapchain is {}x{} but the surface is now {}x{} (frame {}): recreating it",
                      swap_->getWidth(), swap_->getHeight(), width, height, frames_.load());
      // Images the presentation engine may still hold go first.
      Quiesce();
      // Plume sizes the swapchain from the window, which keeps answering the size its buffers were last given:
      // give it the surface's own.
      const int32_t window_w = ANativeWindow_getWidth(window_), window_h = ANativeWindow_getHeight(window_);
      if (uint32_t(window_w) != width || uint32_t(window_h) != height) {
        const int32_t set = ANativeWindow_setBuffersGeometry(window_, int32_t(width), int32_t(height), 0);
        REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume window said {}x{}; buffers set to {}x{} (result {}, now {}x{})",
                        window_w, window_h, width, height, set, ANativeWindow_getWidth(window_),
                        ANativeWindow_getHeight(window_));
      }
      surface_w_ = width;
      surface_h_ = height;
      const bool resized = ResizeSwapchain();
      if (resized && swap_->getWidth() == width && swap_->getHeight() == height) {
        REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume swapchain recreated at {}x{} ({} images)", swap_->getWidth(),
                        swap_->getHeight(), swap_->getTextureCount());
      } else {
        REXLOG_CAT_ERROR(rex::log::renut, "Renut: Plume swapchain resize to {}x{} {}: it is {}x{}", width, height,
                         resized ? "gave another size" : "FAILED", swap_->getWidth(), swap_->getHeight());
      }
      shown_rect_[0] = -1;
      LogSurface("after following the surface");
    }
    return;
  }
  // Now and then, ask the surface itself too and log once each size that disagrees with the swapchain, in case
  // a change ever arrives without Java seeing it.
  if (++presents_since_check_ < 120) return;
  presents_since_check_ = 0;
  auto* chain = static_cast<VulkanSwapChain*>(swap_.get());
  VkSurfaceCapabilitiesKHR caps{};
  if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, chain->surface, &caps) != VK_SUCCESS ||
      caps.currentExtent.width == UINT32_MAX) {
    return;
  }
  // The phone was turned upside down: the surface keeps its size, so Java reports nothing, and only its
  // transform says it. The frames are turned the new way from the next swapchain on (until then the compositor
  // makes up the difference).
  if (prerotate_ && caps.currentTransform != surface_transform_) {
    REXLOG_CAT_INFO(rex::log::renut,
                    "Renut: Plume surface transform is {} now (the swapchain was made under {}): recreating it",
                    TransformName(caps.currentTransform), TransformName(surface_transform_));
    ResizeSwapchain();
    // (whatever was made, this transform has been answered: one try each time it changes)
    surface_transform_ = caps.currentTransform;
    return;
  }
  // (a fitted or turned swapchain makes the window answer its images' size)
  if (caps.currentExtent.width == extent_.width && caps.currentExtent.height == extent_.height) return;
  const uint32_t sw = swap_->getWidth(), sh = swap_->getHeight();
  if (caps.currentExtent.width == sw && caps.currentExtent.height == sh) {
    logged_extent_w_ = logged_extent_h_ = 0;
  } else if (caps.currentExtent.width != logged_extent_w_ || caps.currentExtent.height != logged_extent_h_) {
    logged_extent_w_ = caps.currentExtent.width;
    logged_extent_h_ = caps.currentExtent.height;
    REXLOG_CAT_WARN(rex::log::renut,
                    "Renut: Plume surface extent {}x{} (transform {}) differs from the {}x{} swapchain (frame {})",
                    caps.currentExtent.width, caps.currentExtent.height, TransformName(caps.currentTransform), sw, sh,
                    frames_.load());
  }
}

void Presenter::LogSurface(const char* when) {
  if (!swap_) {
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume surface ({}): no swapchain", when);
    return;
  }
  auto* chain = static_cast<VulkanSwapChain*>(swap_.get());
  VkSurfaceCapabilitiesKHR caps{};
  const VkResult result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, chain->surface, &caps);
  REXLOG_CAT_INFO(rex::log::renut,
                  "Renut: Plume surface ({}): window {}x{} format {}; swapchain {}x{}, {} images, present mode {}",
                  when, ANativeWindow_getWidth(window_), ANativeWindow_getHeight(window_),
                  ANativeWindow_getFormat(window_), swap_->getWidth(), swap_->getHeight(), swap_->getTextureCount(),
                  int(chain->createdPresentMode));
  if (result != VK_SUCCESS) {
    REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume surface ({}): vkGetPhysicalDeviceSurfaceCapabilitiesKHR = {}", when,
                    int(result));
    return;
  }
  // The extent is the window's own shape (the Mali reports 1920x1200 under "rotate 90" on a tablet held in
  // landscape): the compositor turns the images after when preTransform is identity, and the images are made
  // turned when it is the surface's (renut_plume_present_prerotate, ResizeSwapchain).
  REXLOG_CAT_INFO(rex::log::renut,
                  "Renut: Plume surface ({}): currentExtent {}x{}, extent {}x{}..{}x{}, transform {} "
                  "(supported {:#x}), images {}..{}",
                  when, caps.currentExtent.width, caps.currentExtent.height, caps.minImageExtent.width,
                  caps.minImageExtent.height, caps.maxImageExtent.width, caps.maxImageExtent.height,
                  TransformName(caps.currentTransform), uint32_t(caps.supportedTransforms), caps.minImageCount,
                  caps.maxImageCount);
}

bool Presenter::AttachWindow(PlumeWindow* window) {
  // Waits for a present that was already under way when the surface died.
  std::lock_guard swap_lock(swap_mutex_);
  try {
    ANativeWindow_acquire(window);
    // A present still waiting is for the dead surface; everything queued before the pause has to finish before
    // the old swapchain goes, as it may still hold images the presentation engine is showing.
    Drop();
    WaitForAllSets();
    vkDeviceWaitIdle(vk_);
    release_.clear();
    pass_.DropImages();
    swap_.reset();
    ANativeWindow_release(window_);
    window_ = window;
    // The new surface's size is the window's until Java reports one for it (FollowSurfaceSize).
    surface_w_ = uint32_t(std::max(ANativeWindow_getWidth(window_), 0));
    surface_h_ = uint32_t(std::max(ANativeWindow_getHeight(window_), 0));
    MakeSwapchain();
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume swapchain recreated ({}x{})", swap_->getWidth(),
                    swap_->getHeight());
    // A new surface: whatever Java said about the old one no longer counts, and the next size it reports for
    // this one is taken again even if it equals an earlier one.
    size_serial_ = 0;
    shown_rect_[0] = -1;
    LogSurface("new surface");
    return true;
  } catch (const std::exception& e) {
    REXLOG_CAT_ERROR(rex::log::renut, "Renut: {}", e.what());
    return false;
  }
}

// ---------------------------------------------------------------------------------------------------------------
// A frame

void Presenter::Show(RenderTexture* source, uint32_t width, uint32_t height, uint32_t set_index) {
  std::lock_guard swap_lock(swap_mutex_);
  // The last frame's present is made before this one acquires (the present thread has usually made it already).
  Flush();
  if (swap_) {
    FollowPresentMode();
    FollowSurfaceSize();
    if (fit_) FollowFrameSize(source, width, height);
    // The pass was lost (a framebuffer the driver would not make) under a turned swapchain: a blit cannot turn.
    if (!pass_.ready && transform_ != VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ResizeSwapchain();
  }
  set_index %= kPlumeFramesInFlight;
  Set& set = sets_[set_index];
  WaitForSet(set_index);
  uint32_t index = 0;
  if (!swap_ || !swap_->acquireTexture(set.acquire.get(), &index)) {
    // The frame still runs (it was submitted on its own): only its picture is not shown.
    const int32_t window_w = ANativeWindow_getWidth(window_), window_h = ANativeWindow_getHeight(window_);
    if (swap_ && (window_w <= 0 || window_h <= 0)) {
      // The surface is gone (Android answers a negative size): Plume would clamp that to the largest extent and
      // fail, leaving the swapchain's size at 4096x4096. The new surface comes through AttachWindow.
      REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume acquire failed (frame {}) on a dead surface ({}x{}); no resize",
                      frames_.load(), window_w, window_h);
    } else if (swap_) {
      const bool resized = ResizeSwapchain();
      REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume acquire failed (frame {}); swapchain resize {} ({}x{}, {} images)",
                      frames_.load(), resized ? "ok" : "FAILED", swap_->getWidth(), swap_->getHeight(),
                      swap_->getTextureCount());
      LogSurface("after a failed acquire");
    } else {
      REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume present with no swapchain (frame {})", frames_.load());
    }
    return;
  }
  Record(set, set_index, swap_->getTexture(index), source, width, height);
  // After the frame on the same queue, waiting for the image only now: the frame's own submission did not.
  const RenderCommandList* list = set.commands.get();
  auto* wait = set.acquire.get();
  auto* signal = release_[index].get();
  queue_->executeCommandLists(&list, 1, &wait, 1, &signal, 1, set.fence.get());
  set.pending = true;
  Post(index, signal);
  if (frames_.fetch_add(1) == 0) {
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume presented its first frame");
  }
}

void Presenter::Record(Set& set, uint32_t set_index, RenderTexture* target, RenderTexture* source, uint32_t width,
                       uint32_t height) {
  set.commands->begin();
  VkCommandBuffer cb = static_cast<VulkanCommandList*>(set.commands.get())->vk;
  VkImage dst = static_cast<VulkanTexture*>(target)->vk;
  // Black around a letterboxed frame; the game's last clear colour otherwise.
  VkClearColorValue background{};
  if (!source) {
    std::lock_guard lock(color_mutex_);
    for (int i = 0; i < 4; ++i) background.float32[i] = clear_color_[i];
  }
  // The images as they were made (the layer may have fitted and turned them), and the picture as the player
  // sees it: a quarter turn swaps its sides.
  const VkExtent2D extent =
      extent_.width && extent_.height ? extent_ : VkExtent2D{swap_->getWidth(), swap_->getHeight()};
  const bool sideways =
      transform_ == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR || transform_ == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR;
  // Letterbox: keep the guest's aspect ratio inside the picture.
  const float sw = float(sideways ? extent.height : extent.width);
  const float sh = float(sideways ? extent.width : extent.height);
  int32_t x = 0, y = 0, w = 0, h = 0;
  if (source && width && height) {
    const float scale = std::min(sw / float(width), sh / float(height));
    w = int32_t(float(width) * scale), h = int32_t(float(height) * scale);
    x = (int32_t(sw) - w) / 2, y = (int32_t(sh) - h) / 2;
    if (shown_rect_[0] != x || shown_rect_[1] != y || shown_rect_[2] != w || shown_rect_[3] != h) {
      REXLOG_CAT_INFO(rex::log::renut,
                      "Renut: Plume shows the {}x{} frame at {}x{}+{}+{} of the {}x{} picture (images {}x{}, {}; "
                      "frame {})",
                      width, height, w, h, x, y, uint32_t(sw), uint32_t(sh), extent.width, extent.height,
                      TransformName(transform_), frames_.load());
      shown_rect_[0] = x;
      shown_rect_[1] = y;
      shown_rect_[2] = w;
      shown_rect_[3] = h;
    }
  }
  const auto* chain = static_cast<VulkanSwapChain*>(swap_.get());
  const Pass::Image* image =
      pass_.ready ? pass_.ImageFor(dst, chain->pickedSurfaceFormat.format, extent, driver_) : nullptr;
  if (pass_.ready && !image) {
    REXLOG_CAT_ERROR(rex::log::renut,
                     "Renut: Plume present pass: no framebuffer for a {}x{} swapchain image (format {}, pass {}); "
                     "frames are blitted from now on",
                     extent.width, extent.height, int(chain->pickedSurfaceFormat.format), int(pass_.format));
    pass_.ready = false;
  }
  if (image) {
    // One pass: the image is cleared as the pass begins (in the tiles, not by a fill of its own) and the frame
    // is a rectangle sampled from its texture, which the caller left in SHADER_READ.
    auto* texture = static_cast<VulkanTexture*>(source);
    const bool draw = texture && texture->imageView != VK_NULL_HANDLE && w > 0 && h > 0;
    const VkDescriptorSet descriptors = pass_.sets[set_index];
    if (draw) {
      VkDescriptorImageInfo sampled{pass_.sampler, texture->imageView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
      VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
      write.dstSet = descriptors;
      write.dstBinding = 0;
      write.descriptorCount = 1;
      write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
      write.pImageInfo = &sampled;
      vkUpdateDescriptorSets(pass_.device, 1, &write, 0, nullptr);
    }
    VkClearValue clear{};
    clear.color = background;
    VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    begin.renderPass = pass_.pass;
    begin.framebuffer = image->framebuffer;
    begin.renderArea = {{0, 0}, extent};
    begin.clearValueCount = 1;
    begin.pClearValues = &clear;
    vkCmdBeginRenderPass(cb, &begin, VK_SUBPASS_CONTENTS_INLINE);
    if (draw) {
      const float texture_w = float(std::max<uint32_t>(uint32_t(texture->desc.width), 1u));
      const float texture_h = float(std::max<uint32_t>(uint32_t(texture->desc.height), 1u));
      PresentConstants constants{};
      // The picture is turned against the turn the compositor leaves out: a point (x, y) of it, y down, goes to
      // (-y, x) under "rotate 90", (-x, -y) under 180 and (y, -x) under 270. By columns.
      switch (transform_) {
        case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR:
          constants.turn[1] = 1.f, constants.turn[2] = -1.f;
          break;
        case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR:
          constants.turn[0] = -1.f, constants.turn[3] = -1.f;
          break;
        case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR:
          constants.turn[1] = -1.f, constants.turn[2] = 1.f;
          break;
        default:
          constants.turn[0] = 1.f, constants.turn[3] = 1.f;
          break;
      }
      constants.extent[0] = float(w) / sw;
      constants.extent[1] = float(h) / sh;
      constants.uv_scale[0] = float(width) / texture_w;
      constants.uv_scale[1] = float(height) / texture_h;
      constants.uv_limit[0] = (float(width) - 0.5f) / texture_w;
      constants.uv_limit[1] = (float(height) - 0.5f) / texture_h;
      const VkViewport viewport{0.f, 0.f, float(extent.width), float(extent.height), 0.f, 1.f};
      const VkRect2D scissor{{0, 0}, extent};
      vkCmdSetViewport(cb, 0, 1, &viewport);
      vkCmdSetScissor(cb, 0, 1, &scissor);
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pass_.pipeline);
      vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pass_.layout, 0, 1, &descriptors, 0, nullptr);
      vkCmdPushConstants(cb, pass_.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                         sizeof(constants), &constants);
      vkCmdDraw(cb, 4, 1, 0, 0);
    }
    vkCmdEndRenderPass(cb);
    // The pass left the image ready to present; Plume, whose barriers go by what it last set, is told.
    static_cast<VulkanTexture*>(target)->textureLayout = RenderTextureLayout::PRESENT;
  } else {
    set.commands->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(target, RenderTextureLayout::COPY_DEST));
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cb, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &background, 1, &range);
    if (source && w > 0 && h > 0) {
      // The caller left the texture to be sampled (Samples) and the pass was lost since: the blit takes it as a
      // copy source and gives it back.
      if (samples_) {
        set.commands->barriers(RenderBarrierStage::COPY,
                               RenderTextureBarrier(source, RenderTextureLayout::COPY_SOURCE));
      }
      VkImageBlit blit{};
      blit.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      blit.srcOffsets[1] = {int32_t(width), int32_t(height), 1};
      blit.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
      blit.dstOffsets[0] = {x, y, 0};
      blit.dstOffsets[1] = {x + w, y + h, 1};
      vkCmdBlitImage(cb, static_cast<VulkanTexture*>(source)->vk, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst,
                     VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &blit, VK_FILTER_LINEAR);
      if (samples_) {
        set.commands->barriers(RenderBarrierStage::GRAPHICS,
                               RenderTextureBarrier(source, RenderTextureLayout::SHADER_READ));
      }
    }
    set.commands->barriers(RenderBarrierStage::NONE, RenderTextureBarrier(target, RenderTextureLayout::PRESENT));
  }
  set.commands->end();
}

void Presenter::WaitForSet(uint32_t set_index) {
  Set& set = sets_[set_index % kPlumeFramesInFlight];
  if (!set.pending) return;
  queue_->waitForCommandFence(set.fence.get());
  set.pending = false;
}

void Presenter::WaitForAllSets() {
  for (uint32_t i = 0; i < kPlumeFramesInFlight; ++i) WaitForSet(i);
}

void Presenter::Quiesce() {
  Flush();
  WaitForAllSets();
}

// ---------------------------------------------------------------------------------------------------------------
// The present thread

// Show made the last present (Flush) before it acquired, so none is waiting here.
void Presenter::Post(uint32_t index, RenderCommandSemaphore* wait) {
  {
    std::lock_guard lock(job_mutex_);
    job_ = {swap_.get(), index, wait};
    job_pending_ = true;
  }
  job_cv_.notify_one();
}

bool Presenter::Take(Job& job) {
  std::lock_guard lock(job_mutex_);
  if (!job_pending_) return false;
  job = job_;
  job_pending_ = false;
  return true;
}

void Presenter::Flush() {
  Job job;
  if (Take(job)) job.swap->present(job.index, &job.wait, 1);
}

void Presenter::Drop() {
  std::lock_guard lock(job_mutex_);
  job_pending_ = false;
}

void Presenter::Run() {
  pthread_setname_np(pthread_self(), "PlumePresent");
  for (;;) {
    {
      std::unique_lock lock(job_mutex_);
      job_cv_.wait(lock, [this] { return job_pending_ || stop_; });
      if (stop_) return;
    }
    // Taken under the swapchain's lock: a Flush or Drop made meanwhile leaves nothing to take.
    std::lock_guard swap_lock(swap_mutex_);
    Flush();
  }
}

}  // namespace renut
