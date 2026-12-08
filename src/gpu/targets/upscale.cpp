// Snapdragon Game Super Resolution 2 (github.com/SnapdragonStudios/snapdragon-gsr, BSD-3-Clause), its two-pass
// compute variant, on the scene.
//
// With renut_plume_sgsr2 at a preset (quality 3/4, balanced 2/3, performance 1/2 of the internal resolution, the
// picture's size here called the target or the screen's) the game is kept in MSAA mode 1 or more, so it draws
// the 3D scene into its MSAA pair (0x82F9EB38 colour, EB44 depth) and the post-processing and the interface into
// the single-sample pair (EB40 / EB48). The host draws the first pair smaller (Targets::SurfaceTarget,
// Target::upscale_scene) and the second at the screen's size. At the scene's end (sub_8227A9F0, the last of the
// scene's resolves: its depth, then its colour, with the transparent objects in and no post-processing yet) the
// hook records the camera the scene was drawn with (kOpUpscaleScene); this file turns the colour resolve that
// follows into the upscale, whose output is the texture the game's composite then reads at the screen's size.
//
// The game draws no motion vectors: the motion is the camera's, reprojected from the depth by the convert pass
// with the current and previous view-projection. The scene's draws through the viewport transform are moved by
// a sub-pixel jitter (Draw adds jitter_x_ / jitter_y_ to their viewport), a Halton (2, 3) sequence.
#include "gpu/core/internal.h"
#include "platform/log.h"
#include "plume/shaders/host_shaders.h"

namespace renut::gpu {

namespace {

// Row-vector 4x4 matrices (Direct3D's: v' = v * M), row-major.
void Multiply(const float* a, const float* b, float* out) {
  for (int r = 0; r < 4; ++r) {
    for (int c = 0; c < 4; ++c) {
      float sum = 0.f;
      for (int k = 0; k < 4; ++k) sum += a[r * 4 + k] * b[k * 4 + c];
      out[r * 4 + c] = sum;
    }
  }
}

bool Invert(const float* m, float* out) {
  float inv[16];
  inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] +
           m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
  inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] -
           m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
  inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] +
           m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
  inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] -
            m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
  inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] -
           m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
  inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] +
           m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
  inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] -
           m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
  inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] +
            m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
  inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] +
           m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
  inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] -
           m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
  inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] +
            m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
  inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] -
            m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
  inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] -
           m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
  inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] +
           m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
  inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] -
            m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
  inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] +
            m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
  const float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
  if (!std::isfinite(det) || std::fabs(det) < 1e-20f) return false;
  for (int i = 0; i < 16; ++i) out[i] = inv[i] / det;
  return true;
}

float Halton(uint32_t index, uint32_t base) {
  float f = 1.f, r = 0.f;
  while (index) {
    f /= float(base);
    r += f * float(index % base);
    index /= base;
  }
  return r;
}

// What the shaders take as push constants (sgsr2_convert.comp, sgsr2_upscale.comp).
struct Params {
  float clip_to_prev_clip[16];
  float sizes[4];            // render width, height, display width, height
  float jitter_exposure[4];  // jitter x, y, pre-exposure, horizontal FOV factor
  float misc[4];             // minimum lerp contribution, reset, same camera, unused
};
static_assert(sizeof(Params) == 112);

struct MotionPush {
  float curr_wvp[16];
  float prev_wvp[16];
};
static_assert(sizeof(MotionPush) == 128);

bool MatrixChanged(const float* a, const float* b) {
  for (int i = 0; i < 16; ++i) {
    if (std::fabs(a[i] - b[i]) > 1e-5f) return true;
  }
  return false;
}

// The camera moved further than a frame of play moves it: a cut, a respawn, a teleport.
constexpr float kCutDistance = 5.f;
constexpr float kCutCosine = 0.866f;  // 30 degrees
constexpr float kCutFovRadians = 5.f * 3.14159265f / 180.f;

}  // namespace

void Upscale::NativeSceneCamera(const uint32_t* w) {
  armed_ = false;
  depth_key_ = 0;
  if (!backend.targets.upscale_ || failed_) return;
  float view[16], proj[16];
  std::memcpy(view, w + 3, sizeof(view));
  std::memcpy(proj, w + 19, sizeof(proj));
  Multiply(view, proj, view_proj_);
  // Where the camera is and looks (the view's rows hold the world axes in their columns: forward is -z).
  for (int j = 0; j < 3; ++j) {
    camera_pos_[j] = -(view[12] * view[j * 4 + 0] + view[13] * view[j * 4 + 1] + view[14] * view[j * 4 + 2]);
    camera_forward_[j] = -view[j * 4 + 2];
  }
  fov_y_ = proj[5] != 0.f ? 2.f * std::atan(1.f / proj[5]) : 0.f;
  camera_object_ = w[2];
  camera_valid_ = (w[1] & 1) != 0;
  drawn_jitter_x_ = jitter_x_;
  drawn_jitter_y_ = jitter_y_;
  armed_ = true;
}

void Upscale::SetPendingObject(const uint32_t* w) {
  if (!backend.targets.upscale_ || failed_) {
    pending_object_valid_ = false;
    return;
  }
  pending_object_key_ = uint64_t(w[1]) | (uint64_t(w[2]) << 32);
  std::memcpy(pending_object_world_, w + 3, sizeof(pending_object_world_));
  pending_object_valid_ = true;
}

void Upscale::NoteDynamicDraw(RenderBuffer* vertex_buffer, uint64_t vertex_offset, uint32_t vertex_stride,
                              uint32_t vertex_format, RenderBuffer* index_buffer, RenderFormat index_format,
                              uint32_t index_count, uint32_t first_index, int32_t base_vertex) {
  if (!pending_object_valid_ || !vertex_buffer || !index_buffer || !index_count) return;
  std::array<float, 16> curr;
  std::memcpy(curr.data(), pending_object_world_, sizeof(pending_object_world_));
  curr_objects_[pending_object_key_] = curr;
  auto it = prev_objects_.find(pending_object_key_);
  if (it == prev_objects_.end() || !MatrixChanged(curr.data(), it->second.data())) return;
  if (dynamic_draws_.size() >= 1024) return;
  DynamicDraw d;
  d.vertex_buffer = vertex_buffer;
  d.vertex_offset = vertex_offset;
  d.vertex_stride = vertex_stride;
  d.vertex_format = vertex_format;
  d.index_buffer = index_buffer;
  d.index_format = index_format;
  d.index_count = index_count;
  d.first_index = first_index;
  d.base_vertex = base_vertex;
  std::memcpy(d.curr_world, curr.data(), sizeof(d.curr_world));
  std::memcpy(d.prev_world, it->second.data(), sizeof(d.prev_world));
  dynamic_draws_.push_back(d);
}

void Upscale::NoteDepthResolve(const Target& source, uint32_t address, RenderFormat format) {
  if (armed_ && source.upscale_scene && format == RenderFormat::R32G32_FLOAT) {
    depth_key_ = Targets::ResolvedKey(address, format);
    depth_address_ = address;
  }
}

bool Upscale::Wants(const Target& source, bool depth) const {
  return armed_ && !failed_ && !depth && depth_key_ && source.upscale_scene && !source.depth &&
         source.scale < backend.targets.target_scale_ &&
         (source.format == RenderFormat::R8G8B8A8_UNORM || source.format == RenderFormat::R16G16B16A16_FLOAT);
}

void Upscale::DisplayDepth(Resolved& depth, RenderTexture* low_color, Resolved& dest, uint32_t display_w,
                           uint32_t display_h, const void* params, uint32_t params_size) {
  // What follows the scene (the depth of field, the fog, the depth the interface is tested against) is drawn at
  // the target's size and reads the scene's depth by its pixel position: from the smaller texture it took the
  // depth of a point twice as far from the corner at half size (buildings' outlines in the sky, blocky edges).
  // The smaller texture becomes the spare (Resolved::Spare): the next scene's depth resolves take it back.
  RenderTexture* small = depth.texture.get();
  RenderTextureLayout small_layout = depth.layout;
  Resolved& full = backend.targets.GetResolved(depth_address_, depth.format, display_w, display_h,
                                               backend.targets.target_scale_, true);
  if (&full != &depth || !full.texture || full.texture.get() == small || full.spare.texture.get() != small) return;
  // The spare's layout is tracked there now.
  full.spare.layout = small_layout;
  VkDevice vk_device = static_cast<VulkanDevice*>(backend.device_)->vk;
  VkDescriptorSet set = VK_NULL_HANDLE;
  VkDescriptorSetAllocateInfo alloc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  alloc.descriptorPool = pool_[backend.slot_];
  alloc.descriptorSetCount = 1;
  alloc.pSetLayouts = &depth_set_layout_;
  if (vkAllocateDescriptorSets(vk_device, &alloc, &set) != VK_SUCCESS) return;
  ++pool_used_[backend.slot_];
  auto view = [](RenderTexture* texture) { return static_cast<VulkanTexture*>(texture)->imageView; };
  constexpr VkImageLayout kRead = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  const VkDescriptorImageInfo images[4] = {{nearest_, view(small), kRead},
                                           {nearest_, view(low_color), kRead},
                                           {nearest_, view(dest.texture.get()), kRead},
                                           {VK_NULL_HANDLE, view(full.texture.get()), VK_IMAGE_LAYOUT_GENERAL}};
  VkWriteDescriptorSet writes[4] = {};
  for (uint32_t i = 0; i < 4; ++i) {
    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].dstSet = set;
    writes[i].dstBinding = i;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = i == 3 ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[i].pImageInfo = &images[i];
  }
  vkUpdateDescriptorSets(vk_device, 4, writes, 0, nullptr);
  // The upscaled colour was just written by the upscale pass (compute) and is read by both DisplayDepth (compute)
  // and the game's post-processing/bloom bright pass (graphics/fragment), so synchronize both stages.
  const RenderTextureBarrier before[2] = {RenderTextureBarrier(dest.texture.get(), RenderTextureLayout::SHADER_READ),
                                          RenderTextureBarrier(full.texture.get(), RenderTextureLayout::GENERAL)};
  backend.recorder.L()->barriers(RenderBarrierStage::GRAPHICS | RenderBarrierStage::COMPUTE, before, 2);
  dest.layout = RenderTextureLayout::SHADER_READ;
  full.layout = RenderTextureLayout::GENERAL;
  VkCommandBuffer cb = static_cast<VulkanCommandList*>(backend.recorder.L())->vk;
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, depth_pipeline_);
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, depth_layout_, 0, 1, &set, 0, nullptr);
  vkCmdPushConstants(cb, depth_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, params_size, params);
  vkCmdDispatch(cb, (display_w + 7) / 8, (display_h + 7) / 8, 1);
  const RenderTextureBarrier after_depth = RenderTextureBarrier(full.texture.get(), RenderTextureLayout::SHADER_READ);
  backend.recorder.L()->barriers(RenderBarrierStage::GRAPHICS | RenderBarrierStage::COMPUTE, after_depth);
  full.layout = RenderTextureLayout::SHADER_READ;
  full.scale = backend.targets.target_scale_;
  ++full.generation;
  if (full.descriptor) backend.targets.SetTexture2D(full.descriptor, full.texture.get());
  backend.targets.InvalidateResolvedAddress(depth_address_);
}

void Upscale::NextJitter(uint32_t render_w, uint32_t display_w) {
  // As FSR 2 sizes it: 8 phases at the screen's resolution, times the square of the scale.
  const float ratio = render_w ? float(display_w) / float(render_w) : 1.f;
  const uint32_t phases = std::max(8u, uint32_t(std::ceil(8.f * ratio * ratio)));
  jitter_index_ = (jitter_index_ + 1) % phases;
  jitter_x_ = Halton(jitter_index_ + 1, 2) - 0.5f;
  jitter_y_ = Halton(jitter_index_ + 1, 3) - 0.5f;
}

bool Upscale::CreatePipelines() {
  if (convert_pipeline_ != VK_NULL_HANDLE) return true;
  if (failed_) return false;
  failed_ = true;
  VkDevice vk_device = static_cast<VulkanDevice*>(backend.device_)->vk;
  auto module = [&](const uint32_t* code, size_t bytes, VkShaderModule& out) {
    VkShaderModuleCreateInfo info = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    info.codeSize = bytes;
    info.pCode = code;
    return vkCreateShaderModule(vk_device, &info, nullptr, &out) == VK_SUCCESS;
  };
  if (!module(k_sgsr2_convert_comp, sizeof(k_sgsr2_convert_comp), convert_module_) ||
      !module(k_sgsr2_depth_comp, sizeof(k_sgsr2_depth_comp), depth_module_) ||
      !module(k_sgsr2_motion_vert, sizeof(k_sgsr2_motion_vert), motion_vert_module_) ||
      !module(k_sgsr2_motion_frag, sizeof(k_sgsr2_motion_frag), motion_frag_module_) ||
      !module(k_sgsr2_upscale_comp, sizeof(k_sgsr2_upscale_comp), upscale_module_[0]) ||
      !module(k_sgsr2_upscale_rgba8_comp, sizeof(k_sgsr2_upscale_rgba8_comp), upscale_module_[1])) {
    return false;
  }
  auto set_layout = [&](const VkDescriptorType* types, uint32_t count, VkShaderStageFlags stage,
                        VkDescriptorSetLayout& out) {
    VkDescriptorSetLayoutBinding bindings[6] = {};
    for (uint32_t i = 0; i < count; ++i) {
      bindings[i].binding = i;
      bindings[i].descriptorType = types[i];
      bindings[i].descriptorCount = 1;
      bindings[i].stageFlags = stage;
    }
    VkDescriptorSetLayoutCreateInfo info = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    info.bindingCount = count;
    info.pBindings = bindings;
    return vkCreateDescriptorSetLayout(vk_device, &info, nullptr, &out) == VK_SUCCESS;
  };
  constexpr VkDescriptorType kSampled = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  constexpr VkDescriptorType kStorage = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
  const VkDescriptorType convert_types[4] = {kSampled, kSampled, kStorage, kStorage};
  const VkDescriptorType upscale_types[6] = {kSampled, kSampled, kSampled, kSampled, kStorage, kStorage};
  const VkDescriptorType depth_types[4] = {kSampled, kSampled, kSampled, kStorage};
  const VkDescriptorType motion_types[1] = {kSampled};
  if (!set_layout(convert_types, 4, VK_SHADER_STAGE_COMPUTE_BIT, convert_set_layout_) ||
      !set_layout(upscale_types, 6, VK_SHADER_STAGE_COMPUTE_BIT, upscale_set_layout_) ||
      !set_layout(depth_types, 4, VK_SHADER_STAGE_COMPUTE_BIT, depth_set_layout_) ||
      !set_layout(motion_types, 1, VK_SHADER_STAGE_FRAGMENT_BIT, motion_set_layout_)) {
    return false;
  }
  auto pipeline_layout = [&](VkDescriptorSetLayout set, VkShaderStageFlags push_stage, uint32_t push_size,
                             VkPipelineLayout& out) {
    VkPushConstantRange range = {push_stage, 0, push_size};
    VkPipelineLayoutCreateInfo info = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    info.setLayoutCount = 1;
    info.pSetLayouts = &set;
    info.pushConstantRangeCount = 1;
    info.pPushConstantRanges = &range;
    return vkCreatePipelineLayout(vk_device, &info, nullptr, &out) == VK_SUCCESS;
  };
  if (!pipeline_layout(convert_set_layout_, VK_SHADER_STAGE_COMPUTE_BIT, sizeof(Params), convert_layout_) ||
      !pipeline_layout(upscale_set_layout_, VK_SHADER_STAGE_COMPUTE_BIT, sizeof(Params), upscale_layout_) ||
      !pipeline_layout(depth_set_layout_, VK_SHADER_STAGE_COMPUTE_BIT, sizeof(Params), depth_layout_) ||
      !pipeline_layout(motion_set_layout_, VK_SHADER_STAGE_VERTEX_BIT, sizeof(MotionPush), motion_layout_)) {
    return false;
  }
  {
    VkAttachmentDescription att = {};
    att.format = VK_FORMAT_R16G16B16A16_SFLOAT;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    att.finalLayout = VK_IMAGE_LAYOUT_GENERAL;
    VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass = {};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &ref;
    VkSubpassDependency dep = {};
    dep.srcSubpass = 0;
    dep.dstSubpass = VK_SUBPASS_EXTERNAL;
    dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dep.dstStageMask = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    dep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo rp = {VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    rp.attachmentCount = 1;
    rp.pAttachments = &att;
    rp.subpassCount = 1;
    rp.pSubpasses = &subpass;
    rp.dependencyCount = 1;
    rp.pDependencies = &dep;
    if (vkCreateRenderPass(vk_device, &rp, nullptr, &motion_render_pass_) != VK_SUCCESS) return false;
  }
  auto pipeline = [&](VkShaderModule shader, VkPipelineLayout layout, VkPipeline& out) {
    VkComputePipelineCreateInfo info = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    info.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    info.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    info.stage.module = shader;
    info.stage.pName = "main";
    info.layout = layout;
    if (vkCreateComputePipelines(vk_device, VK_NULL_HANDLE, 1, &info, nullptr, &out) != VK_SUCCESS) {
      out = VK_NULL_HANDLE;
      return false;
    }
    return true;
  };
  if (!pipeline(upscale_module_[0], upscale_layout_, upscale_pipeline_[0]) ||
      !pipeline(upscale_module_[1], upscale_layout_, upscale_pipeline_[1]) ||
      !pipeline(depth_module_, depth_layout_, depth_pipeline_)) {
    return false;
  }
  auto sampler = [&](VkFilter filter, VkSampler& out) {
    VkSamplerCreateInfo info = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.magFilter = info.minFilter = filter;
    info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.addressModeU = info.addressModeV = info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    info.maxLod = 0.f;
    return vkCreateSampler(vk_device, &info, nullptr, &out) == VK_SUCCESS;
  };
  if (!sampler(VK_FILTER_NEAREST, nearest_) || !sampler(VK_FILTER_LINEAR, linear_)) return false;
  // Per run: 2 + 1 + 4 + 3 sampled, 2 + 2 + 1 storage, in four sets.
  const VkDescriptorPoolSize sizes[2] = {{kSampled, 10 * (kSetsPerSlot / 4)}, {kStorage, 5 * (kSetsPerSlot / 4)}};
  for (uint32_t i = 0; i < kPlumeFramesInFlight; ++i) {
    VkDescriptorPoolCreateInfo info = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    info.maxSets = kSetsPerSlot;
    info.poolSizeCount = 2;
    info.pPoolSizes = sizes;
    if (vkCreateDescriptorPool(vk_device, &info, nullptr, &pool_[i]) != VK_SUCCESS) {
      pool_[i] = VK_NULL_HANDLE;
      return false;
    }
  }
  // Last, so that a pipeline here means the rest was made.
  if (!pipeline(convert_module_, convert_layout_, convert_pipeline_)) return false;
  failed_ = false;
  return true;
}

bool Upscale::EnsureImages(uint32_t render_w, uint32_t render_h, uint32_t display_w, uint32_t display_h,
                           RenderFormat input_format, uint32_t input_samples) {
  auto retire = [&](std::unique_ptr<RenderTexture>& texture) {
    uint32_t no_descriptor = 0;
    backend.targets.RetireTexture(texture, no_descriptor);
  };
  if (input_samples > 1 && (!averaged_ || averaged_format_ != input_format || render_w != render_w_ ||
                            render_h != render_h_)) {
    retire(averaged_);
    averaged_ = backend.device_->createTexture(RenderTextureDesc::Texture2D(render_w, render_h, 1, input_format));
    averaged_format_ = input_format;
    if (!averaged_) return false;
  }
  if (motion_ && render_w == render_w_ && render_h == render_h_ && display_w == display_w_ && display_h == display_h_) {
    return true;
  }
  if (motion_framebuffer_ != VK_NULL_HANDLE) {
    if (auto* renderer = PlumeRenderer::Get()) renderer->WaitForAllSlots();
    vkDestroyFramebuffer(static_cast<VulkanDevice*>(backend.device_)->vk, motion_framebuffer_, nullptr);
    motion_framebuffer_ = VK_NULL_HANDLE;
  }
  retire(motion_);
  retire(ycocg_);
  retire(history_[0]);
  retire(history_[1]);
  render_w_ = render_w, render_h_ = render_h, display_w_ = display_w, display_h_ = display_h;
  const auto storage = RenderTextureFlag::STORAGE;
  RenderTextureDesc motion_desc =
      RenderTextureDesc::ColorTarget(render_w, render_h, RenderFormat::R16G16B16A16_FLOAT);
  motion_desc.flags |= RenderTextureFlag::STORAGE;
  motion_ = backend.device_->createTexture(motion_desc);
  ycocg_ = backend.device_->createTexture(RenderTextureDesc::Texture2D(render_w, render_h, 1, RenderFormat::R32_UINT, storage));
  for (auto& history : history_) {
    history = backend.device_->createTexture(
        RenderTextureDesc::Texture2D(display_w, display_h, 1, RenderFormat::R16G16B16A16_FLOAT, storage));
  }
  if (!motion_ || !ycocg_ || !history_[0] || !history_[1]) {
    motion_.reset();
    return false;
  }
  {
    VkImageView att = static_cast<VulkanTexture*>(motion_.get())->imageView;
    VkFramebufferCreateInfo fb = {VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    fb.renderPass = motion_render_pass_;
    fb.attachmentCount = 1;
    fb.pAttachments = &att;
    fb.width = render_w;
    fb.height = render_h;
    fb.layers = 1;
    if (vkCreateFramebuffer(static_cast<VulkanDevice*>(backend.device_)->vk, &fb, nullptr, &motion_framebuffer_) !=
        VK_SUCCESS) {
      motion_framebuffer_ = VK_NULL_HANDLE;
    }
  }
  // The histories start black, with nothing in their alpha (a NaN there would stay in the picture).
  RenderTextureBarrier to_copy[2] = {RenderTextureBarrier(history_[0].get(), RenderTextureLayout::COPY_DEST),
                                     RenderTextureBarrier(history_[1].get(), RenderTextureLayout::COPY_DEST)};
  backend.recorder.L()->barriers(RenderBarrierStage::COPY, to_copy, 2);
  VkCommandBuffer cb = static_cast<VulkanCommandList*>(backend.recorder.L())->vk;
  const VkClearColorValue black = {};
  VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  for (auto& history : history_) {
    vkCmdClearColorImage(cb, static_cast<VulkanTexture*>(history.get())->vk, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                         &black, 1, &range);
  }
  backend.targets.bound_framebuffer_ = nullptr;
  reset_ = true;
  return true;
}

VkPipeline Upscale::MotionPipeline(uint32_t vertex_format, uint32_t stride) {
  const uint64_t key = (uint64_t(vertex_format) << 32) | stride;
  if (auto it = motion_pipelines_.find(key); it != motion_pipelines_.end()) return it->second;
  VkFormat vk_format = VK_FORMAT_UNDEFINED;
  uint32_t swizzle_yxw = 0;
  if (vertex_format == 32) {
    vk_format = VK_FORMAT_R16G16B16A16_SFLOAT;
    swizzle_yxw = 1;
  } else if (vertex_format == 57) {
    vk_format = VK_FORMAT_R32G32B32_SFLOAT;
  } else if (vertex_format == 38) {
    vk_format = VK_FORMAT_R32G32B32A32_SFLOAT;
  } else {
    motion_pipelines_[key] = VK_NULL_HANDLE;
    return VK_NULL_HANDLE;
  }
  VkSpecializationMapEntry spec_entry = {0, 0, sizeof(uint32_t)};
  VkSpecializationInfo spec_info = {1, &spec_entry, sizeof(uint32_t), &swizzle_yxw};
  VkPipelineShaderStageCreateInfo stages[2] = {};
  stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module = motion_vert_module_;
  stages[0].pName = "main";
  stages[0].pSpecializationInfo = &spec_info;
  stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module = motion_frag_module_;
  stages[1].pName = "main";

  VkVertexInputBindingDescription binding = {0, stride, VK_VERTEX_INPUT_RATE_VERTEX};
  VkVertexInputAttributeDescription attr = {0, 0, vk_format, 0};
  VkPipelineVertexInputStateCreateInfo vi = {VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
  vi.vertexBindingDescriptionCount = 1;
  vi.pVertexBindingDescriptions = &binding;
  vi.vertexAttributeDescriptionCount = 1;
  vi.pVertexAttributeDescriptions = &attr;

  VkPipelineInputAssemblyStateCreateInfo ia = {VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
  ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

  VkPipelineViewportStateCreateInfo vp = {VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
  vp.viewportCount = 1;
  vp.scissorCount = 1;

  VkPipelineRasterizationStateCreateInfo rs = {VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
  rs.polygonMode = VK_POLYGON_MODE_FILL;
  rs.cullMode = VK_CULL_MODE_NONE;
  rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
  rs.lineWidth = 1.0f;

  VkPipelineMultisampleStateCreateInfo ms = {VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
  ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

  VkPipelineColorBlendAttachmentState cb_att = {};
  cb_att.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
  VkPipelineColorBlendStateCreateInfo cb_state = {VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
  cb_state.attachmentCount = 1;
  cb_state.pAttachments = &cb_att;

  const VkDynamicState dyn_states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dyn = {VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
  dyn.dynamicStateCount = 2;
  dyn.pDynamicStates = dyn_states;

  VkGraphicsPipelineCreateInfo info = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
  info.stageCount = 2;
  info.pStages = stages;
  info.pVertexInputState = &vi;
  info.pInputAssemblyState = &ia;
  info.pViewportState = &vp;
  info.pRasterizationState = &rs;
  info.pMultisampleState = &ms;
  info.pColorBlendState = &cb_state;
  info.pDynamicState = &dyn;
  info.layout = motion_layout_;
  info.renderPass = motion_render_pass_;

  VkPipeline pipe = VK_NULL_HANDLE;
  if (vkCreateGraphicsPipelines(static_cast<VulkanDevice*>(backend.device_)->vk, VK_NULL_HANDLE, 1, &info, nullptr,
                                &pipe) != VK_SUCCESS) {
    pipe = VK_NULL_HANDLE;
  }
  motion_pipelines_[key] = pipe;
  return pipe;
}

void Upscale::RenderDynamicMotion(Resolved& depth, uint32_t w, uint32_t h) {
  VkDevice vk_device = static_cast<VulkanDevice*>(backend.device_)->vk;
  VkDescriptorSet set = VK_NULL_HANDLE;
  VkDescriptorSetAllocateInfo alloc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  alloc.descriptorPool = pool_[backend.slot_];
  alloc.descriptorSetCount = 1;
  alloc.pSetLayouts = &motion_set_layout_;
  if (vkAllocateDescriptorSets(vk_device, &alloc, &set) != VK_SUCCESS) return;
  ++pool_used_[backend.slot_];

  VkDescriptorImageInfo depth_img = {nearest_, static_cast<VulkanTexture*>(depth.texture.get())->imageView,
                                     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
  VkWriteDescriptorSet write = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet = set;
  write.dstBinding = 0;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  write.pImageInfo = &depth_img;
  vkUpdateDescriptorSets(vk_device, 1, &write, 0, nullptr);

  VkCommandBuffer cb = static_cast<VulkanCommandList*>(backend.recorder.L())->vk;
  VkImageMemoryBarrier to_rt = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  to_rt.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  to_rt.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  to_rt.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
  to_rt.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
  to_rt.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  to_rt.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  to_rt.image = static_cast<VulkanTexture*>(motion_.get())->vk;
  to_rt.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
  vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0,
                       nullptr, 0, nullptr, 1, &to_rt);

  VkRenderPassBeginInfo rp = {VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
  rp.renderPass = motion_render_pass_;
  rp.framebuffer = motion_framebuffer_;
  rp.renderArea = {{0, 0}, {w, h}};
  vkCmdBeginRenderPass(cb, &rp, VK_SUBPASS_CONTENTS_INLINE);

  VkViewport viewport = {drawn_jitter_x_, drawn_jitter_y_, float(w), float(h), 0.f, 1.f};
  VkRect2D scissor = {{0, 0}, {w, h}};
  vkCmdSetViewport(cb, 0, 1, &viewport);
  vkCmdSetScissor(cb, 0, 1, &scissor);
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, motion_layout_, 0, 1, &set, 0, nullptr);

  VkPipeline bound_pipe = VK_NULL_HANDLE;
  for (const DynamicDraw& d : dynamic_draws_) {
    VkPipeline pipe = MotionPipeline(d.vertex_format, d.vertex_stride);
    if (pipe == VK_NULL_HANDLE) continue;
    if (pipe != bound_pipe) {
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
      bound_pipe = pipe;
    }
    MotionPush push;
    Multiply(d.curr_world, view_proj_, push.curr_wvp);
    Multiply(d.prev_world, prev_view_proj_, push.prev_wvp);
    vkCmdPushConstants(cb, motion_layout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), &push);
    VkBuffer vb = static_cast<VulkanBuffer*>(d.vertex_buffer)->vk;
    vkCmdBindVertexBuffers(cb, 0, 1, &vb, &d.vertex_offset);
    VkBuffer ib = static_cast<VulkanBuffer*>(d.index_buffer)->vk;
    vkCmdBindIndexBuffer(cb, ib, 0, d.index_format == RenderFormat::R32_UINT ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
    vkCmdDrawIndexed(cb, d.index_count, 1, d.first_index, d.base_vertex, 0);
  }
  vkCmdEndRenderPass(cb);
  // Invalidate cached graphics state disturbed by the raw Vulkan dynamic-motion pass.
  backend.recorder.bound_pipeline_ = nullptr;
  backend.recorder.bound_texture_set_ = VK_NULL_HANDLE;
  std::fill(std::begin(backend.recorder.bound_constant_offsets_),
            std::end(backend.recorder.bound_constant_offsets_), UINT32_MAX);
  backend.recorder.viewport_bound_ = backend.recorder.scissor_bound_ = false;
  backend.targets.state_bound_ = false;
  backend.targets.bound_vertex_buffers_[0] = {};
  backend.targets.bound_index_buffer_ = nullptr;
}

bool Upscale::Run(Target& source, uint32_t w, uint32_t h, Resolved& dest, uint32_t display_w, uint32_t display_h) {
  armed_ = false;
  const uint32_t slot = backend.slot_;
  Resolved* depth = nullptr;
  if (auto it = backend.targets.resolved_.find(depth_key_); it != backend.targets.resolved_.end()) {
    Resolved& r = it->second;
    if (r.texture && !r.alias && r.format == RenderFormat::R32G32_FLOAT && r.scale == source.scale) depth = &r;
  }
  depth_key_ = 0;
  const int output = dest.format == RenderFormat::R8G8B8A8_UNORM ? 1 : dest.format == RenderFormat::R16G16B16A16_FLOAT ? 0 : -1;
  display_w = std::min(display_w, dest.width);
  display_h = std::min(display_h, dest.height);
  w = std::min(w, depth ? depth->width : 0u);
  h = std::min(h, depth ? depth->height : 0u);
  auto fail = [&](const char* why) {
    ++failures_;
    if (failures_ <= 8) REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume SGSR2 not run: {}", why);
    jitter_x_ = jitter_y_ = 0.f;
    reset_ = true;
    curr_objects_.clear();
    dynamic_draws_.clear();
    return false;
  };
  if (!depth) return fail("no depth resolve of the scene before its colour");
  if (output < 0 || !dest.storage || !dest.texture) return fail("the scene's texture is not RGBA8 or RGBA16F storage");
  if (!w || !h || !display_w || !display_h) return fail("empty");
  if (!CreatePipelines()) {
    jitter_x_ = jitter_y_ = 0.f;
    return fail("pipelines not made");
  }
  if (pool_used_[slot] + 4 > kSetsPerSlot) return fail("descriptor sets used up this frame");
  if (!EnsureImages(w, h, display_w, display_h, source.format, source.samples)) return fail("images not made");

  // The parameters, and whether the history still stands.
  float inverse[16];
  const bool invertible = Invert(view_proj_, inverse);
  const bool consecutive = last_run_frame_ != UINT64_MAX && backend.swaps_ <= last_run_frame_ + 1;
  bool reset = reset_ || !prev_valid_ || !consecutive || !camera_valid_ || camera_object_ != prev_camera_object_ ||
               !invertible;
  if (!reset) {
    const float dx = camera_pos_[0] - prev_camera_pos_[0], dy = camera_pos_[1] - prev_camera_pos_[1],
                dz = camera_pos_[2] - prev_camera_pos_[2];
    const float dot = camera_forward_[0] * prev_camera_forward_[0] + camera_forward_[1] * prev_camera_forward_[1] +
                      camera_forward_[2] * prev_camera_forward_[2];
    reset = dx * dx + dy * dy + dz * dz > kCutDistance * kCutDistance || dot < kCutCosine ||
            std::fabs(fov_y_ - prev_fov_y_) > kCutFovRadians;
  }
  float difference = 0.f;
  for (int i = 0; i < 16; ++i) difference += std::fabs(view_proj_[i] - prev_view_proj_[i]);
  const bool same_camera = !reset && difference < 1e-5f;
  Params params = {};
  if (invertible && !reset) {
    Multiply(inverse, prev_view_proj_, params.clip_to_prev_clip);
  } else {
    for (int i = 0; i < 4; ++i) params.clip_to_prev_clip[i * 5] = 1.f;  // no motion
  }
  params.sizes[0] = float(w), params.sizes[1] = float(h);
  params.sizes[2] = float(display_w), params.sizes[3] = float(display_h);
  params.jitter_exposure[0] = drawn_jitter_x_;
  params.jitter_exposure[1] = drawn_jitter_y_;
  params.jitter_exposure[2] = 1.f;
  params.jitter_exposure[3] = std::tan(fov_y_ * 0.5f) * float(w) / float(h);
  params.misc[0] = same_camera ? 0.3f : 0.f;
  params.misc[1] = reset ? 1.f : 0.f;
  params.misc[2] = same_camera ? 1.f : 0.f;

  // The scene's colour, its samples averaged first when it has several.
  RenderTexture* input = source.texture.get();
  if (source.samples > 1) {
    backend.targets.Transition(source.texture.get(), source.layout, RenderTextureLayout::COPY_SOURCE);
    backend.recorder.L()->barriers(RenderBarrierStage::COPY,
                                   RenderTextureBarrier(averaged_.get(), RenderTextureLayout::COPY_DEST));
    const RenderRect region(0, 0, int32_t(w), int32_t(h));
    backend.recorder.L()->resolveTextureRegion(averaged_.get(), 0, 0, source.texture.get(), &region,
                                               RenderResolveMode::AVERAGE);
    input = averaged_.get();
  }
  RenderTexture* prev_history = history_[history_index_].get();
  RenderTexture* history = history_[history_index_ ^ 1].get();

  // One set for each pass, from the slot's pool.
  VkDevice vk_device = static_cast<VulkanDevice*>(backend.device_)->vk;
  VkDescriptorSet sets[2] = {};
  const VkDescriptorSetLayout layouts[2] = {convert_set_layout_, upscale_set_layout_};
  VkDescriptorSetAllocateInfo alloc = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  alloc.descriptorPool = pool_[slot];
  alloc.descriptorSetCount = 2;
  alloc.pSetLayouts = layouts;
  if (vkAllocateDescriptorSets(vk_device, &alloc, sets) != VK_SUCCESS) return fail("descriptor sets not allocated");
  pool_used_[slot] += 2;
  auto view = [](RenderTexture* texture) { return static_cast<VulkanTexture*>(texture)->imageView; };
  constexpr VkImageLayout kRead = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, kGeneral = VK_IMAGE_LAYOUT_GENERAL;
  const VkDescriptorImageInfo convert_images[4] = {{nearest_, view(input), kRead},
                                                   {nearest_, view(depth->texture.get()), kRead},
                                                   {VK_NULL_HANDLE, view(motion_.get()), kGeneral},
                                                   {VK_NULL_HANDLE, view(ycocg_.get()), kGeneral}};
  const VkDescriptorImageInfo upscale_images[6] = {{linear_, view(prev_history), kRead},
                                                   {linear_, view(motion_.get()), kRead},
                                                   {nearest_, view(ycocg_.get()), kRead},
                                                   {linear_, view(input), kRead},
                                                   {VK_NULL_HANDLE, view(history), kGeneral},
                                                   {VK_NULL_HANDLE, view(dest.texture.get()), kGeneral}};
  VkWriteDescriptorSet writes[10] = {};
  for (uint32_t i = 0; i < 10; ++i) {
    const bool first = i < 4;
    const uint32_t binding = first ? i : i - 4;
    writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[i].dstSet = sets[first ? 0 : 1];
    writes[i].dstBinding = binding;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = (first ? binding >= 2 : binding >= 4) ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE
                                                                     : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[i].pImageInfo = first ? &convert_images[binding] : &upscale_images[binding];
  }
  vkUpdateDescriptorSets(vk_device, 10, writes, 0, nullptr);

  // The barriers end any open render pass and name the compute stage, which Targets::Transition's do not.
  const RenderTextureBarrier before[7] = {RenderTextureBarrier(input, RenderTextureLayout::SHADER_READ),
                                          RenderTextureBarrier(depth->texture.get(), RenderTextureLayout::SHADER_READ),
                                          RenderTextureBarrier(motion_.get(), RenderTextureLayout::GENERAL),
                                          RenderTextureBarrier(ycocg_.get(), RenderTextureLayout::GENERAL),
                                          RenderTextureBarrier(prev_history, RenderTextureLayout::SHADER_READ),
                                          RenderTextureBarrier(history, RenderTextureLayout::GENERAL),
                                          RenderTextureBarrier(dest.texture.get(), RenderTextureLayout::GENERAL)};
  backend.recorder.L()->barriers(
      RenderBarrierStage::GRAPHICS | RenderBarrierStage::COMPUTE | RenderBarrierStage::COPY, before, 7);
  if (input == source.texture.get()) source.layout = RenderTextureLayout::SHADER_READ;
  depth->layout = RenderTextureLayout::SHADER_READ;
  dest.layout = RenderTextureLayout::GENERAL;
  backend.targets.bound_framebuffer_ = nullptr;
  backend.stats_.barriers += 1;
  VkCommandBuffer cb = static_cast<VulkanCommandList*>(backend.recorder.L())->vk;
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, convert_pipeline_);
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, convert_layout_, 0, 1, &sets[0], 0, nullptr);
  vkCmdPushConstants(cb, convert_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(params), &params);
  vkCmdDispatch(cb, (w + 7) / 8, (h + 7) / 8, 1);
  if (!reset && !dynamic_draws_.empty() && motion_framebuffer_ != VK_NULL_HANDLE) {
    RenderDynamicMotion(*depth, w, h);
  }
  const RenderTextureBarrier between[2] = {RenderTextureBarrier(motion_.get(), RenderTextureLayout::SHADER_READ),
                                           RenderTextureBarrier(ycocg_.get(), RenderTextureLayout::SHADER_READ)};
  backend.recorder.L()->barriers(RenderBarrierStage::COMPUTE, between, 2);
  vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, upscale_pipeline_[output]);
  vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, upscale_layout_, 0, 1, &sets[1], 0, nullptr);
  vkCmdPushConstants(cb, upscale_layout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(params), &params);
  vkCmdDispatch(cb, (display_w + 7) / 8, (display_h + 7) / 8, 1);
  // The compute layout's push constants may disturb the graphics ones.
  backend.targets.pushed_constants_[0] = backend.targets.pushed_constants_[1] = backend.targets.pushed_constants_[2] = UINT64_MAX;
  std::fill(std::begin(backend.recorder.bound_constant_offsets_),
            std::end(backend.recorder.bound_constant_offsets_), UINT32_MAX);

  DisplayDepth(*depth, input, dest, display_w, display_h, &params, sizeof(params));

  // This frame becomes the previous one.
  std::memcpy(prev_view_proj_, view_proj_, sizeof(view_proj_));
  std::memcpy(prev_camera_pos_, camera_pos_, sizeof(camera_pos_));
  std::memcpy(prev_camera_forward_, camera_forward_, sizeof(camera_forward_));
  prev_fov_y_ = fov_y_;
  prev_camera_object_ = camera_object_;
  prev_valid_ = true;
  prev_objects_.swap(curr_objects_);
  curr_objects_.clear();
  dynamic_draws_.clear();
  reset_ = false;
  history_index_ ^= 1;
  last_run_frame_ = backend.swaps_;
  NextJitter(w, display_w);
  return true;
}

void Upscale::ReleaseSlot(uint32_t slot) {
  if (!pool_used_[slot] || pool_[slot] == VK_NULL_HANDLE) return;
  vkResetDescriptorPool(static_cast<VulkanDevice*>(backend.device_)->vk, pool_[slot], 0);
  pool_used_[slot] = 0;
}

void Upscale::Destroy() {
  VkDevice vk_device = static_cast<VulkanDevice*>(backend.device_)->vk;
  for (uint32_t i = 0; i < kPlumeFramesInFlight; ++i) {
    if (pool_[i] != VK_NULL_HANDLE) vkDestroyDescriptorPool(vk_device, pool_[i], nullptr);
    pool_[i] = VK_NULL_HANDLE;
    pool_used_[i] = 0;
  }
  for (auto& [key, pipe] : motion_pipelines_) {
    if (pipe != VK_NULL_HANDLE) vkDestroyPipeline(vk_device, pipe, nullptr);
  }
  motion_pipelines_.clear();
  if (motion_framebuffer_ != VK_NULL_HANDLE) {
    vkDestroyFramebuffer(vk_device, motion_framebuffer_, nullptr);
    motion_framebuffer_ = VK_NULL_HANDLE;
  }
  if (motion_render_pass_ != VK_NULL_HANDLE) {
    vkDestroyRenderPass(vk_device, motion_render_pass_, nullptr);
    motion_render_pass_ = VK_NULL_HANDLE;
  }
  for (VkPipeline* pipeline : {&convert_pipeline_, &upscale_pipeline_[0], &upscale_pipeline_[1], &depth_pipeline_}) {
    if (*pipeline != VK_NULL_HANDLE) vkDestroyPipeline(vk_device, *pipeline, nullptr);
    *pipeline = VK_NULL_HANDLE;
  }
  for (VkPipelineLayout* layout : {&convert_layout_, &upscale_layout_, &depth_layout_, &motion_layout_}) {
    if (*layout != VK_NULL_HANDLE) vkDestroyPipelineLayout(vk_device, *layout, nullptr);
    *layout = VK_NULL_HANDLE;
  }
  for (VkDescriptorSetLayout* layout :
       {&convert_set_layout_, &upscale_set_layout_, &depth_set_layout_, &motion_set_layout_}) {
    if (*layout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(vk_device, *layout, nullptr);
    *layout = VK_NULL_HANDLE;
  }
  for (VkShaderModule* shader : {&convert_module_, &upscale_module_[0], &upscale_module_[1], &depth_module_,
                                 &motion_vert_module_, &motion_frag_module_}) {
    if (*shader != VK_NULL_HANDLE) vkDestroyShaderModule(vk_device, *shader, nullptr);
    *shader = VK_NULL_HANDLE;
  }
  prev_objects_.clear();
  curr_objects_.clear();
  dynamic_draws_.clear();
  pending_object_valid_ = false;
  for (VkSampler* sampler : {&nearest_, &linear_}) {
    if (*sampler != VK_NULL_HANDLE) vkDestroySampler(vk_device, *sampler, nullptr);
    *sampler = VK_NULL_HANDLE;
  }
  motion_.reset();
  ycocg_.reset();
  history_[0].reset();
  history_[1].reset();
  averaged_.reset();
  render_w_ = render_h_ = display_w_ = display_h_ = 0;
  failed_ = false;
  armed_ = false;
  reset_ = true;
}

}  // namespace renut::gpu
