// IssueSwap: the guest frame's present.
#include "gpu/core/internal.h"
#include "platform/guest.h"
#include "platform/log.h"
#include "platform/settings.h"

#include <unistd.h>

namespace renut::gpu {

void Swap::IssueSwap(uint32_t frontbuffer_ptr, uint32_t frontbuffer_width,
                                      uint32_t frontbuffer_height) {
  auto* renderer = PlumeRenderer::Get();
  ExecutorBusy busy;
  // Everything the lists hold for this frame, before it is shown (from the
  // ring's swap; a present the lists hold has run what came before it).
  if (!backend.lists.native_presenting_) backend.lists.RunNative(UINT32_MAX);
  backend.targets.EvictSurfaceTargets();
  native_d3d::NativeReport(backend.swaps_, backend.lists.native_draws_, backend.lists.native_bad_,
                           [this] { return backend.targets.SurfaceReport(); });
  backend.recorder.FlushDeferred();
  // The draws whose pipeline was not ready over the last 300 frames, when there were any.
  if (backend.swaps_ % 300 == 0) {
    static uint64_t last_waits = 0;
    const uint64_t waits = backend.stats_.pipeline_waits - last_waits;
    if (waits) {
      REXLOG_CAT_INFO(rex::log::renut,
                      "Renut: Plume draws whose pipeline was not ready in the last 300 frames: {} built it at the draw",
                      waits);
    }
    last_waits = backend.stats_.pipeline_waits;
  }
  // Before anything is picked for presenting: the one that is moves on to
  // COPY_SOURCE below, which is a transition of its own.
  backend.resolve.FlushImagesForNextFrame();
  RenderTexture* source = nullptr;
  // The renderer samples the frame in a pass of its own (it is in SHADER_READ already, from the flush above:
  // no barrier), or blits it from a copy source.
  const RenderTextureLayout present_layout =
      renderer && renderer->PresentSamples() ? RenderTextureLayout::SHADER_READ : RenderTextureLayout::COPY_SOURCE;
  Resolved* found = backend.draw.FindResolved(frontbuffer_ptr);
  if (found && found->texture) {
    Resolved& r = *found;
    backend.targets.Transition(r.texture.get(), r.layout, present_layout);
    source = r.texture.get();
    // The guest's front buffer size in the texture's host pixels: smaller or larger than the guest's with the
    // internal resolution option (Resolved::scale).
    const auto at_scale = [&](uint32_t guest) {
      return uint32_t((uint64_t(guest) * r.scale + kScaleFull - 1) / kScaleFull);
    };
    frontbuffer_width = std::min(at_scale(frontbuffer_width), r.width);
    frontbuffer_height = std::min(at_scale(frontbuffer_height), r.height);
  }
  if (!source && (backend.swaps_ < 5 || backend.swaps_ % 600 == 0)) {
    REXLOG_CAT_WARN(rex::log::renut, "Renut: Plume swap {}: front {:08X} {}x{} not among the {} resolved targets (nothing to show)",
                backend.swaps_, frontbuffer_ptr, frontbuffer_width, frontbuffer_height, backend.targets.resolved_.size());
  }
  bool snap_dump = false;
  if (snap_taken_ && backend.resolve.snap_) {
    backend.targets.Transition(backend.resolve.snap_.get(), backend.resolve.snap_layout_, RenderTextureLayout::COPY_SOURCE);
    source = backend.resolve.snap_.get();
    frontbuffer_width = std::min(frontbuffer_width, snap_width_);
    frontbuffer_height = std::min(frontbuffer_height, snap_height_);
    const std::string root = backend.miss_dump_directory_.substr(0, backend.miss_dump_directory_.rfind('/'));
    if (!backend.miss_dump_directory_.empty() && access((root + "/plume-snap-dump").c_str(), F_OK) == 0) {
      snap_dump_row_ = (snap_width_ + 63) & ~63u;
      snap_dump_ = backend.device_->createBuffer(RenderBufferDesc::ReadbackBuffer(uint64_t(snap_dump_row_) * snap_height_ * 4));
      if (snap_dump_) {
        CopyTextureToBuffer(backend.recorder.L(), snap_dump_.get(), backend.resolve.snap_.get(), snap_width_, snap_height_, snap_dump_row_, 0, 0,
                            nullptr);
        snap_dump = true;
      }
    }
    backend.targets.Transition(backend.resolve.snap_.get(), backend.resolve.snap_layout_, present_layout);
  }
  snap_taken_ = false;
  snap_seen_ = 0;
  backend.streams.RecordWritebacks();
  // FlushImagesForNextFrame already closed any open pass with its barriers.
  backend.recorder.L()->end();
  backend.recorder.list_open_ = false;
  const auto submit_start = std::chrono::steady_clock::now();
  if (renderer) {
    renderer->SubmitAndPresent(backend.targets.list_, source, frontbuffer_width, frontbuffer_height, backend.slot_);
    if (writeback_ && !writeback_fast_ && !backend.streams.writebacks_[backend.slot_].empty()) {
      renderer->WaitForSlot(backend.slot_);
      backend.streams.ApplyWritebacks(backend.slot_);
    }
  }
  const auto submit_end = std::chrono::steady_clock::now();
  backend.stats_.submit_us +=
      uint64_t(std::chrono::duration_cast<std::chrono::microseconds>(submit_end - submit_start).count());
  if (frame_start_.time_since_epoch().count()) {
    backend.stats_.frame_us += uint64_t(
        std::chrono::duration_cast<std::chrono::microseconds>(submit_end - frame_start_).count());
  }
  frame_start_ = submit_end;
  // The frame is on its way: hold the command thread, and with it the game
  // behind its fences, to the rate the player chose (unlimited has nothing to wait for).
  {
    static pacing::Pacer pacer;
    pacer.Wait(pacing::Target());
  }
  if (snap_dump && renderer) {
    renderer->WaitForAllSlots();
    const std::string root = backend.miss_dump_directory_.substr(0, backend.miss_dump_directory_.rfind('/'));
    if (FILE* file = std::fopen((root + "/plume-snap.rgba").c_str(), "wb")) {
      std::fprintf(file, "%u %u %u %u\n", snap_width_, snap_height_, snap_dump_row_, uint32_t(snap_format_));
      std::fwrite(snap_dump_->map(), 4, size_t(snap_dump_row_) * snap_height_, file);
      snap_dump_->unmap();
      std::fclose(file);
    }
    std::remove((root + "/plume-snap-dump").c_str());
    if (snap_shader_) {
      std::remove((root + "/plume-snap-shader").c_str());
      snap_shader_ = 0;
    }
    snap_dump_.reset();
    REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume snapshot written ({}x{}, format {})", snap_width_, snap_height_, uint32_t(snap_format_));
  }
  const uint64_t cpu_now = ThreadCpuMicroseconds();
  if (cpu_at_swap_) backend.stats_.cp_cpu_us += cpu_now - cpu_at_swap_;
  cpu_at_swap_ = cpu_now;
  ++backend.swaps_;
  if (g_predict.queued.load(std::memory_order_relaxed)) backend.pipelines.PredictPipelines();
  // The settings that can change while the game runs are cvars, read here each
  // frame (no file is touched): a change takes effect at the next swap.
  {
    const int poly_offset = std::clamp(renut::GetSettings().plume_poly_offset_percent.Get(), 0, 1600);
    if ((poly_offset != 0) != poly_offset_ || poly_offset * 0.01f != poly_offset_scale_) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume polygon offset {} x{}", poly_offset ? "on" : "off", poly_offset * 0.01f);
    }
    poly_offset_ = poly_offset != 0;
    poly_offset_scale_ = poly_offset * 0.01f;

    backend.draw.ui_depth_fix_ = renut::GetSettings().plume_ui_depth_fix.Get();
    const int hiz = std::clamp(renut::GetSettings().plume_hiz.Get(), 0, 2);
    if (uint32_t(hiz) != backend.hiz.mode_) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume Hi-Z mode {} (0 off, 1 counts, 2 frustum/scissor/clip plane)", hiz);
    }
    backend.hiz.mode_ = uint32_t(hiz);

    const int bc = std::clamp(renut::GetSettings().plume_bc_textures.Get(), 0, 1);
    if (uint32_t(bc) != bc_mode_) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume BC textures {}: the 2D guest textures are uploaded again", bc ? "on" : "off");
      bc_mode_ = uint32_t(bc);
      // Every 2D texture is rebuilt in the other form the next time it is drawn.
      for (auto& [key, texture] : backend.targets.guest_textures_) backend.targets.RetireGuestTexture(texture);
      backend.targets.guest_textures_.clear();
      backend.textures.texture_memo_.Clear();
      ++backend.targets.object_epoch_;
    }

    const int quality = std::clamp(renut::GetSettings().plume_texture_quality.Get(), 0, 2);
    if (uint32_t(quality) != backend.texture_quality_) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume texture quality {} (each texture is uploaded again when it is next drawn)",
                  quality == 0 ? "full" : quality == 1 ? "half" : "quarter");
      backend.texture_quality_ = uint32_t(quality);
    }

    if (const uint32_t aniso = backend.AnisoLevel(renut::GetSettings().plume_aniso_max.Get()); aniso != backend.aniso_max_) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume anisotropic filtering: up to {}x (samplers are made again when next used)", aniso);
      backend.aniso_max_ = aniso;
    }

    backend.targets.RefreshQuality();
    // The pipelines compiled since the last write go to disk (cheap when none are new, and at most
    // every 15 s otherwise): the process is usually killed, not shut down, and what only a pause saves
    // is compiled again at the next launch, which is what holds the loading screens.
    SavePlumePipelineCache();
    backend.no_shadows_ = renut::GetSettings().plume_no_shadows.Get();
    backend.no_bloom_ = renut::GetSettings().plume_no_bloom.Get();
    const int adaptive = std::clamp(renut::GetSettings().plume_adaptive_patches.Get(), 0, 1);
    if (uint32_t(adaptive) != adaptive_mode_) {
      REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume adaptive patches {}", adaptive ? "on" : "off");
    }
    adaptive_mode_ = uint32_t(adaptive);

    const uint32_t percent = uint32_t(std::clamp(renut::GetSettings().plume_water_tess_percent.Get(), 10, 100));
    if (percent != patch_level_percent_) REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume water tessellation at {}%", percent);
    patch_level_percent_ = percent;

    const uint32_t minimum =
        backend.no_shadows_ ? UINT32_MAX : uint32_t(std::max(renut::GetSettings().plume_shadow_min_indices.Get(), 0));
    if (minimum != shadow_min_indices_) REXLOG_CAT_INFO(rex::log::renut, "Renut: Plume shadow casters under {} indices dropped", minimum);
    shadow_min_indices_ = minimum;
  }
  // A range nothing has exported into for a while goes back to guest memory.
  // Emitters export every frame they are alive, so a couple of seconds is
  // plenty. At 600 frames a range outlived the level that exported into it:
  // the next level reused the memory for ordinary meshes, and every block it
  // wrote with the bytes the range's snapshot already held kept the old
  // level's exported vertices - triangles across the screen after a few
  // trips between Showdown Town and Nutty Acres.
  for (auto it = backend.streams.exports_.begin(); it != backend.streams.exports_.end();) {
    if (it->second.exported_frame + 30 < backend.swaps_) {
      backend.streams.retired_buffers_[backend.slot_].push_back(std::move(it->second.buffer));
      ++backend.draw.export_epoch_;
      it = backend.streams.exports_.erase(it);
    } else {
      ++it;
    }
  }
  backend.targets.BeginFrame();
}

}  // namespace renut::gpu
