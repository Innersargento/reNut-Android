#pragma once
// GPU backend subsystem Recorder. See backend.h.
#include "gpu/core/types.h"

namespace renut::gpu {

class GpuBackend;

struct Recorder {
  explicit Recorder(GpuBackend& owner) : backend(owner) {}
  GpuBackend& backend;

  uint32_t bound_constant_offsets_[kConstantBindings];
  // Per-draw textures: the draw texture set the list has bound at set 0 (GpuBackend::DrawTextureSet).
  VkDescriptorSet bound_texture_set_ = VK_NULL_HANDLE;
  // What the list has bound, to leave unchanged state alone (StartList resets).
  RenderViewport bound_viewport_;
  RenderRect bound_scissor_;
  bool viewport_bound_ = false, scissor_bound_ = false;
  void BindIndexBuffer(RenderBuffer* buffer, RenderFormat format);
  std::unique_ptr<RenderCommandFence> fence_;
  bool list_open_ = false;
  const RenderPipeline* bound_pipeline_ = nullptr;
  std::vector<RecentDraw> recent_draws_ = std::vector<RecentDraw>(kRecentDraws);
  std::atomic<uint64_t> recent_draw_count_{0};
  std::unordered_map<uint64_t, uint64_t> pair_first_frame_;
  // Draws recorded: one in eight asks for its pair's first frame.
  uint64_t drawn_ = 0;
  void ReportDeviceLost();
  std::vector<DrawPacket> deferred_, flushing_;
  std::vector<uint32_t> defer_order_, defer_group_start_;
  std::unordered_map<const RenderPipeline*, uint32_t> defer_groups_;
  // cvar renut_plume_no_shadows
  void FlushDeferred(uint32_t reason = 0);
  void EmitDraw(const DrawPacket& pk, const DeferredSlot* slots, uint32_t slot_count);
  // A draw ready to record: queued for the recording thread, or recorded here.
  void Submit(const DrawPacket& pk, const DeferredSlot* slots, uint32_t slot_count);
  // The command list, after recording any draws that are waiting.
  RenderCommandList* L();
  std::mutex rec_mutex_;
  std::condition_variable rec_cv_, rec_done_cv_;
  std::deque<RecJob*> rec_queue_;
  // Under rec_mutex_: the recording thread is asleep on rec_cv_, and how many threads wait on rec_done_cv_
  // (SyncRecorder). A batch posted or finished wakes nobody when nobody sleeps: each notify is a futex call.
  bool rec_sleeping_ = false;
  uint32_t rec_done_waiters_ = 0;
  std::vector<RecJob*> rec_free_;
  std::vector<std::unique_ptr<RecJob>> rec_owned_;
  RecJob* rec_pending_ = nullptr;
  // being filled by this thread
  std::atomic<uint64_t> rec_posted_{0}
  , rec_completed_{0};
  bool rec_stop_ = false;
  std::thread::id rec_thread_id_;
  RecWorker rec_worker_;
  bool OnRecorder() const;
  bool RecActive() const;
  void RecQueue(const DrawPacket& pk, const DeferredSlot* slots, uint32_t slot_count);
  void RecPost();
  void SyncRecorder();
  void RecThreadMain();
  uint64_t descriptor_writes_ = 0, descriptor_writes_skipped_ = 0;
};

}  // namespace renut::gpu
