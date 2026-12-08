// Skip walking shadow casters on the CPU when renut_plume_no_shadows is enabled.
//
// Inside the shadow-map job (sub_823B3598), skip the pass executor (sub_823B0698) while keeping
// the map's clear and resolve intact.
#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#include "platform/settings.h"

namespace {
thread_local bool t_skip_shadow_casters = false;
}  // namespace

// BOOL sub_823B3598(job): the shadow-map job.
extern "C" void __imp__sub_823B3598(PPCContext& __restrict, uint8_t*);
REX_HOOK_RAW(sub_823B3598) {
  const bool outer = t_skip_shadow_casters;
  t_skip_shadow_casters = renut::GetSettings().plume_no_shadows.Get();
  __imp__sub_823B3598(ctx, base);
  t_skip_shadow_casters = outer;
}

// void sub_823B0698(job, list, state): draws one render-queue list of a pass.
extern "C" void __imp__sub_823B0698(PPCContext& __restrict, uint8_t*);
REX_HOOK_RAW(sub_823B0698) {
  if (t_skip_shadow_casters) return;
  __imp__sub_823B0698(ctx, base);
}
