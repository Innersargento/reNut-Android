#pragma once
// GPU backend subsystem Draw. See backend.h.
#include "gpu/core/types.h"

namespace renut::gpu {

class GpuBackend;

struct Draw {
  explicit Draw(GpuBackend& owner) : backend(owner) {}
  GpuBackend& backend;

  // Marks the constant blocks (kConstantChunks per stage, each bound on its
  // own - see set 4 in shader_common.h) that a write lands in.
  void MarkConstantsWritten(uint32_t first, uint32_t count);
  bool constants_written_[2][kConstantChunks] = {{true, true, true, true}, {true, true, true, true}};
  // Whether the draw being run came from a predicated packet: the draws come
  // from the native lists, which carry no such packet, so this stays false.
  std::array<BufferRange, 18> native_streams_{};
  bool IssueDraw(xenos::PrimitiveType prim_type, uint32_t index_count,
                 IndexBufferInfo* index_buffer_info, bool major_mode_explicit);
  // The output merger's words - the four blend controls, the color mask, the depth control and the
  // raster mode - decoded once for each distinct set of them. A draw finds its set with a compare
  // against the last one's (Output()), and the pipeline key carries its id instead of the fields.
  struct OutputState {
    static constexpr uint32_t kWords = 7;
    uint32_t words[kWords] = {};
    uint32_t id = 0;  // 1.., in order of first use
    // As the words say: blendEnabled is "not the pass-through blend" (a draw also asks that its
    // target's format blends), the write mask is the color mask's nibble.
    RenderBlendDesc blends[4];
    // Of the depth control, for a draw that tests stencil (the back face shares the front's
    // when the control has no back face).
    RenderStencilFaceDesc stencil_front, stencil_back;
  };
  const OutputState& Output();
  const OutputState* output_ = nullptr;
  uint32_t output_ids_ = 0;
  std::unordered_map<uint64_t, std::unique_ptr<OutputState>> output_states_;
  uint8_t* Pointer(uint64_t offset);
  uint64_t Address(uint64_t offset) const;
  // Bumped whenever a kept stream's buffer can have gone: what a draw found for
  // a vertex stream last time is good while this, the ring generation and the
  // stream's fetch constant are the same (see the stream loop of IssueDraw).
  uint64_t stream_epoch_ = 1;
  // Bumped whenever the set of export ranges changes (what overlaps what).
  uint64_t export_epoch_ = 1;
  std::array<StreamMemo, 17> stream_memo_{};
  std::vector<RenderInputElement> draw_input_elements_;
  std::vector<RenderInputSlot> draw_input_slots_;
  std::vector<RenderSpecConstant> draw_spec_constants_;
  std::unordered_set<uint64_t> missed_pairs_;
  // renut_plume_ui_depth_fix (read each frame).
  bool ui_depth_fix_ = true;
  std::unique_ptr<RenderShader> rect_list_gs_;
  // which classes: 1 framebuffers, 2 textures, 4 views, 8 buffers

  std::unique_ptr<RenderBuffer> upload_;
  // Counted up every time the ring restarts, so a draw can tell that the
  // blocks it placed there were dropped underneath it.
  uint64_t upload_generation_ = 0;
  alignas(16) uint8_t vs_shadow_[kStageConstantSize] = {};
  alignas(16) uint8_t ps_shadow_[kStageConstantSize] = {};
  alignas(16) uint8_t shared_shadow_[RENUT_SHARED_SIZE] = {};
  // Where a draw assembles its shared block before it is compared.
  alignas(16) uint8_t shared_built_[RENUT_SHARED_SIZE] = {};
  // Where each stage's constant blocks were last placed in the ring.
  uint64_t constant_offsets_[2][kConstantChunks] = {
      {UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX}, {UINT64_MAX, UINT64_MAX, UINT64_MAX, UINT64_MAX}};
  uint64_t shared_offset_ = UINT64_MAX;
  // And its second half, from RENUT_SHARED_HOT_SIZE on (binding 9).
  uint64_t shared_cold_offset_ = UINT64_MAX;
  // Per-draw textures: the set of the draw being issued (GpuBackend::DrawTextureSet), for its packet.
  VkDescriptorSet texture_set_ = VK_NULL_HANDLE;
  // The loop constants go into that half only when the guest wrote one.
  bool loop_constants_dirty_ = true;
  // How a vertex shader's relative constant reads (a0, aL) are served: the whole
  // file as one block declared too large for the driver to promote into the
  // constant file. Part of the pipeline key through spec constant 12.
  static constexpr uint32_t rel_constants_mode_ = 2;
  // Where the whole vertex file was last placed in the ring, and what it held.
  uint64_t vs_all_offset_ = UINT64_MAX;
  alignas(16) uint8_t vs_all_shadow_[4096] = {};
  std::vector<DeferredSlot> deferred_slots_, flushing_slots_, draw_slots_;
  uint64_t deferred_signature_ = 0;
  bool in_issue_draw_ = false;
  uint32_t hiz_timer_phase_ = 0;
  LookupMemo<std::unique_ptr<RenderPipeline>, 13> pipeline_memo_;
  std::unordered_set<uint64_t> failed_pipelines_;
  // The texture a fetch at `address` sees: whichever resolve wrote there
  // last, as the memory would hold. The same address is a depth resolve in one
  // phase and a colour resolve in another (the depth-of-field pass also reads
  // the scene depth as 8_8_8_8), and a stale entry of the other kind must not
  // shadow the current one.
  //
  // Asked for every sampled slot of every draw, and nearly always to hear that
  // the texture is not a resolve at all, it walked the whole map each time.
  // The answer only changes when a resolve is made, written or dropped, so it
  // is kept per address until then (InvalidateResolvedLookups), and per frame,
  // where the content check below runs once.
  Resolved* FindResolved(uint32_t address);
  std::vector<PooledStream> stream_pool_ = std::vector<PooledStream>(kStreamPoolSize);
  // Vertex shaders whose patch draws were dropped for want of a domain form, logged once each.
  std::unordered_set<uint64_t> patch_drop_logged_;
};

}  // namespace renut::gpu
