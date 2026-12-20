#pragma once
// GPU backend subsystem Swap. See backend.h.
#include "gpu/core/types.h"

namespace renut::gpu {

class GpuBackend;

struct Swap {
  explicit Swap(GpuBackend& owner) : backend(owner) {}
  GpuBackend& backend;

  void IssueSwap(uint32_t frontbuffer_ptr, uint32_t frontbuffer_width, uint32_t frontbuffer_height);
  uint32_t adaptive_mode_ = 1;
  uint32_t bc_mode_ = 1;
  bool keep_streams_ = true;
  bool depth_alias_ = true;
  // What exporting shaders write stays on the GPU: the draws that read it are
  // served from the export buffers. Copying it back to guest memory a few
  // frames late overwrote memory the game had freed and reused (its asserts
  // fired, then it wrote through garbage pointers or fed the CP garbage), so
  // it is only done, for debugging, while <files>/plume-writeback exists.
  bool writeback_ = false;
  bool writeback_fast_ = true;
  // Debug: <files>/plume-snap holds "<hex address> <n>": the n-th resolve of
  // the frame into that address is copied aside and presented instead of the
  // front buffer, to see an intermediate pass on screen.
  uint32_t snap_address_ = 0, snap_ordinal_ = 0, snap_seen_ = 0;
  // The tallest a draw has rendered, which bounds what a clear may grow.
  std::chrono::steady_clock::time_point frame_start_{};
  uint64_t cpu_at_swap_ = 0;
  uint32_t snap_width_ = 0, snap_height_ = 0;
  RenderFormat snap_format_ = RenderFormat::UNKNOWN;
  bool snap_taken_ = false;
  // Debug: <files>/plume-snap-shader holds a pixel shader hash (hex). With
  // plume-snap-dump present too, the first colour resolve one of its draws
  // samples is snapshotted and dumped, then both files go - for a texture
  // whose resolve address changes every run, like the world portal's photo.
  uint64_t snap_shader_ = 0;
  // Debug: while <files>/plume-snap-dump exists, the next snapshot is also
  // read back into <files>/plume-snap.rgba (a text header, then the texels) -
  // the blit that presents it cannot show the alpha channel.
  std::unique_ptr<RenderBuffer> snap_dump_;
  uint32_t snap_dump_row_ = 0;
  // The game's polygon offset (PA_SU_POLY_OFFSET_*): ground decals - footprints,
  // the tread blocks and skid marks a vehicle leaves - are quads lying on the
  // terrain and ask to be pulled a little toward the camera. Applying it made
  // no visible difference to those marks on open ground (measured 04/10, scales
  // 1 and 16), but on flat planks like the pier's they fight the surface and
  // flicker. Set each frame from renut_plume_poly_offset_percent (0 = off).
  bool poly_offset_ = true;
  float poly_offset_scale_ = 1.0f;
  // Whether each recorded draw leaves its entry in recent_draws_, for the report
  // of a lost device. A hash lookup, ~200 bytes of stream addresses and a few
  // buffer-address calls a draw: on by default only on ARM's own Mali driver
  // (PanVK is left out, like Turnip), which has lost its device on a draw's data.
  bool trail_ = false;
  // renut_plume_water_tess_percent: percent of the guest's tessellation level the water
  // grid uses (100 = as the game sets it).
  uint32_t patch_level_percent_ = 100;
  // renut_plume_shadow_min_indices: shadow casters (depth-only draws into a shadow map)
  // with fewer indices than this are dropped; 0 keeps them all.
  uint32_t shadow_min_indices_ = 0;
  // files/plume-hizskip: 0 tests every draw, 1 (default) samples the meshes that are
  // almost never culled.
  bool hiz_skip_ = true;
  bool rec_enabled_ = true;
};

}  // namespace renut::gpu
