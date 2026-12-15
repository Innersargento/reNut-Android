// Replacements for the SDK's kernel exports that reNut needs to behave
// differently. The SDK is used exactly as released: the recompiled game calls
// an import by a symbol name (`__imp__<Export>`), and the build compiles the
// game's code with that name replaced by `renut_imp_<Export>` for each export
// listed in kernel_overrides.h. What is defined here is therefore what the
// game calls; the SDK's own function stays reachable under its real name for
// whatever the override does not take over.
#include <cstdint>
#include "platform/guest.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include <rex/ppc/context.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/ppc/hook.h>
#include <rex/chrono.h>

#include "guest_address.h"
#include "platform/audio_output.h"
#include "platform/log.h"
#include "host_support.h"
#include "semaphores.h"

#define X(name) extern "C" void __imp__##name(PPCContext& __restrict ctx, uint8_t* base);
#include "kernel_overrides.h"
#undef X

// The audio render client: the app's own audio output takes the three exports over (platform/audio_output.h),
// and the SDK's audio system is not used. Unregistering does not return while the client's callback is running,
// as on the console: Banjo's audio engine destructor (IDB 0x82666C80) relies on it, and the callback
// (sub_82664B70) stores its thread at engine+0x12C while it runs. (The leftover signal the next engine's leader
// would trip on is game_fixes.cpp's, at sub_82664680.)
extern "C" void renut_imp_XAudioRegisterRenderDriverClient(PPCContext& __restrict ctx, uint8_t*) {
  ctx.r3.u64 = renut::audio_output::RegisterClient(ctx.r3.u32, ctx.r4.u32);
}

extern "C" void renut_imp_XAudioUnregisterRenderDriverClient(PPCContext& __restrict ctx, uint8_t*) {
  renut::audio_output::UnregisterClient(ctx.r3.u32);
  ctx.r3.u64 = 0;  // X_ERROR_SUCCESS
}

extern "C" void renut_imp_XAudioSubmitRenderDriverFrame(PPCContext& __restrict ctx, uint8_t*) {
  renut::audio_output::SubmitFrame(ctx.r3.u32, ctx.r4.u32);
  ctx.r3.u64 = 0;  // X_ERROR_SUCCESS
}

// The player's pause (host_support.h): a guest thread parks here, at the point
// where it would have waited, delayed or yielded anyway, and carries on into
// the SDK's own function when the pause is released. Parking a thread anywhere
// else could leave it holding the allocator or a kernel lock that the threads
// still running need.
#define RENUT_PAUSE_POINT(name)                                                 \
  extern "C" void renut_imp_##name(PPCContext& __restrict ctx, uint8_t* base) { \
    renut::WaitIfTitlePaused();                                                 \
    __imp__##name(ctx, base);                                                   \
  }
RENUT_PAUSE_POINT(KeDelayExecutionThread)
RENUT_PAUSE_POINT(NtYieldExecution)
RENUT_PAUSE_POINT(KeWaitForSingleObject)
RENUT_PAUSE_POINT(KeWaitForMultipleObjects)
RENUT_PAUSE_POINT(NtWaitForMultipleObjectsEx)
RENUT_PAUSE_POINT(NtSignalAndWaitForSingleObjectEx)
#undef RENUT_PAUSE_POINT

// A pause point too, and the game's own semaphores are waited on in reNut's code (semaphores.h).
extern "C" void renut_imp_NtWaitForSingleObjectEx(PPCContext& __restrict ctx, uint8_t* base) {
  renut::WaitIfTitlePaused();
  if (renut::semaphores::Wait(ctx, base)) return;
  __imp__NtWaitForSingleObjectEx(ctx, base);
}
