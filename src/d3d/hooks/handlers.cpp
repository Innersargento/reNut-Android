// Layer 1a and 1b handlers: the state setters and the object-binding calls of the
// recompiled Direct3D, taken by the ported versions in state.cpp and bound.cpp.
//
// A handler returns true to take the call; the recompiled function then does not
// run (hooks/layer.cpp, Enter). Calls are still counted for the report and still
// pass through Leave, as every intercepted function does. The setters return
// nothing, so there is no result to leave in r3.
//
// The ports are written from reNut's title-update-3 code with the offsets translated to
// this release (device.h).
#include "d3d/device/bound.h"
#include "d3d/sync/fence.h"
#include "d3d/scene/frame.h"
#include "d3d/device/getters.h"
#include "d3d/device/leaves.h"
#include "d3d/resources/microcode.h"
#include "d3d/device/misc.h"
#include "d3d/resources/resource.h"
#include "d3d/resources/shader.h"
#include "d3d/scene/command_buffers.h"
#include "d3d/scene/startup.h"
#include "d3d/scene/swap.h"
#include "d3d/scene/tiling.h"
#include "d3d/device/internal.h"
#include "d3d/device/state.h"

#include "d3d/hooks/layer.h"
#include "d3d/frontend/native_d3d.h"
#include "guest/host_support.h"
#include "guest/visibility.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstring>

#include <rex/ppc/context.h>

// The recompiled originals UnsetAll hands the shaders to.
extern "C" {
REX_FUNC(D3D_SetSurfaceClip);
REX_FUNC(D3D_CDevice_KickOff);
void __imp__MmAllocatePhysicalMemoryEx(PPCContext& __restrict, uint8_t*);
void __imp__MmFreePhysicalMemory(PPCContext& __restrict, uint8_t*);
void sub_822399D8(PPCContext& __restrict, uint8_t*);  // the game's XMemFree
void sub_82265B90(PPCContext& __restrict, uint8_t*);  // the game's XMemAlloc
void sub_822402A8(PPCContext& __restrict, uint8_t*);  // the calling thread's id
void __imp__KeGetCurrentProcessType(PPCContext& __restrict, uint8_t*);  // the device type
void D3D_CDevice_MarkAsOutOfMemory(PPCContext& __restrict, uint8_t*);
void D3D_ResetDeviceRegisters(PPCContext& __restrict, uint8_t*);
void D3D_InitializeApiState(PPCContext& __restrict, uint8_t*);
void D3D_CDevice_StartNewSegment(PPCContext& __restrict, uint8_t*);
void D3DDevice_BeginVertices(PPCContext& __restrict, uint8_t*);
REX_FUNC(D3D_DestroyResource);  // D3DResource_Destroy
void __imp__D3DDevice_SetVertexShader(PPCContext& __restrict, uint8_t*);
void __imp__D3DDevice_SetPixelShader(PPCContext& __restrict, uint8_t*);
}

namespace renut::d3d::port {
namespace {

// The call being served, for the handlers whose port ends in D3D::SetSurfaceClip
// (internal.h): the original runs on a copy of the caller's context.
struct ActiveCall {
  PPCContext* ctx = nullptr;
  uint8_t* base = nullptr;
};
thread_local ActiveCall active_call;

// Restores the call it found, so a handler that runs inside another one (a game call a
// handler makes that is itself ported) does not leave the outer one without its context.
struct CallScope {
  ActiveCall previous;
  CallScope(PPCContext& ctx, uint8_t* base) : previous(active_call) { active_call = {&ctx, base}; }
  ~CallScope() { active_call = previous; }
};

void RunSurfaceClip(Device device, i32 x1, i32 y1, i32 x2, i32 y2) {
  if (!active_call.ctx)
    return;
  if (renut::native_d3d::SkipSurfaceClipOf(active_call.base, device.va)) {
    renut::native_d3d::RecordSurfaceClip(active_call.base, device.va, u32(x1), u32(y1), u32(x2), u32(y2));
    return;
  }
  PPCContext call = *active_call.ctx;
  call.r3.u32 = device.va;
  call.r4.u32 = u32(x1);
  call.r5.u32 = u32(y1);
  call.r6.u32 = u32(x2);
  call.r7.u32 = u32(y2);
  D3D_SetSurfaceClip(call, active_call.base);  // the hooked D3D_SetSurfaceClip: the front end records it
}

// D3DDevice_SetRenderState_*(device, value)
template <u32 State>
bool RenderState(PPCContext& ctx, uint8_t* base) {
  if constexpr (State == 50) {  // ScissorTestEnable reapplies the scissor
    CallScope scope(ctx, base);
    SetRenderState(DeviceAt(base, ctx.r3.u32), State, ctx.r4.u32);
    return true;
  }
  SetRenderState(DeviceAt(base, ctx.r3.u32), State, ctx.r4.u32);
  return true;
}

// D3DDevice_SetSamplerState_*(device, sampler, value)
template <u32 State>
bool SamplerState(PPCContext& ctx, uint8_t* base) {
  SetSamplerState(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, State, ctx.r5.u32);
  return true;
}

// D3DDevice_GetRenderState_*(device)
template <u32 State>
bool GetRenderStateHook(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u32 = GetRenderState(DeviceAt(base, ctx.r3.u32), State);
  return true;
}

// D3DDevice_GetSamplerState_*(device, sampler)
template <u32 State>
bool GetSamplerStateHook(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u32 = GetSamplerState(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, State);
  return true;
}

// D3DDevice_SetClipPlane(device, index, const float* plane)
bool ClipPlane(PPCContext& ctx, uint8_t* base) {
  const u32 plane = ctx.r5.u32;
  SetClipPlane(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, plane ? renut::GuestPtr(base, plane) : nullptr);
  return true;
}

// D3DDevice_Set{Vertex,Pixel}ShaderConstant{B,I}(device, start, const* data, count)
template <u32 FirstWord, bool Integer>
bool ShaderConstants(PPCContext& ctx, uint8_t* base) {
  const u32 data = ctx.r5.u32;
  const u8* host = data ? renut::GuestPtr(base, data) : nullptr;
  if constexpr (Integer)
    SetShaderConstantsI(DeviceAt(base, ctx.r3.u32), FirstWord, ctx.r4.u32, host, ctx.r6.u32);
  else
    SetShaderConstantsB(DeviceAt(base, ctx.r3.u32), FirstWord, ctx.r4.u32, host, ctx.r6.u32);
  return true;
}

// D3DDevice_SetTexture(device, sampler, texture, PendingMask3), and its inline twin.
bool Texture(PPCContext& ctx, uint8_t* base) {
  SetTexture(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, ctx.r5.u32);
  return true;
}

// D3DDevice_SetStreamSource(device, stream, buffer, offset, stride, PendingMask3)
bool StreamSource(PPCContext& ctx, uint8_t* base) {
  SetStreamSource(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
  return true;
}

bool Indices(PPCContext& ctx, uint8_t* base) {
  SetIndices(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
  return true;
}

bool VertexDeclaration(PPCContext& ctx, uint8_t* base) {
  SetVertexDeclaration(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
  return true;
}

bool Viewport(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  SetViewport(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
  return true;
}

// D3D::SetViewport(device, x, y, width, height, min z, max z) [0x82222F20], the floats in f1-f6.
bool ViewportFloats(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  SetViewportFloats(DeviceAt(base, ctx.r3.u32), float(ctx.f1.f64), float(ctx.f2.f64), float(ctx.f3.f64),
                    float(ctx.f4.f64), float(ctx.f5.f64), float(ctx.f6.f64));
  return true;
}

bool ScissorRect(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  SetScissorRectCall(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
  return true;
}

bool RenderTarget(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  SetRenderTarget(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, ctx.r5.u32);
  return true;
}

bool DepthStencilSurface(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  SetDepthStencilSurface(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
  return true;
}

// The native front end records both predication calls itself (d3d/frontend, in
// OnEnter, ahead of this handler); these keep the device's side.
bool Predication(PPCContext& ctx, uint8_t* base) {
  SetPredication(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
  return true;
}

bool CommandBufferPredication(PPCContext& ctx, uint8_t* base) {
  SetCommandBufferPredication(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, ctx.r5.u32);
  return true;
}

bool ShaderGPRAllocation(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  SetShaderGPRAllocation(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  return true;
}

bool ScreenExtentQueryMode(PPCContext& ctx, uint8_t* base) {
  SetScreenExtentQueryMode(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
  return true;
}

// D3DDevice_FlushHiZStencil is D3D::InvalidateConstants (same address).
bool InvalidateConstantsCall(PPCContext& ctx, uint8_t* base) {
  InvalidateConstants(DeviceAt(base, ctx.r3.u32));
  return true;
}

// UnsetAll's shader unbinding stays the original's: SetVertexShader / SetPixelShader
// run on a copy of the caller's context, as if the game had called them.
struct OriginalShaders {
  PPCContext* ctx;
  uint8_t* base;
  u32 device;
};

void BindNoShader(void* user, bool vertex) {
  auto* original = static_cast<OriginalShaders*>(user);
  // The native shader setters; the original only when one declines (a device recording
  // a command buffer, whose list the recompiled code extends).
  const Device device = DeviceAt(original->base, original->device);
  if (vertex ? SetVertexShader(device, 0) : SetPixelShader(device, 0))
    return;
  PPCContext call = *original->ctx;
  call.r3.u32 = original->device;
  call.r4.u32 = 0;
  (vertex ? __imp__D3DDevice_SetVertexShader : __imp__D3DDevice_SetPixelShader)(call, original->base);
}

bool UnsetAllCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  OriginalShaders original{&ctx, base, ctx.r3.u32};
  ShaderBinder shaders;
  shaders.bind = BindNoShader;
  shaders.user = &original;
  UnsetAll(DeviceAt(base, ctx.r3.u32), shaders);
  return true;
}

// --- Layer 1c ---------------------------------------------------------------

bool ResourceAddRef(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = AddRefResource(GuestOnly(base), ctx.r3.u32);
  return true;
}

// D3DResource_Release: the last release hands the resource to the original
// D3DResource_Destroy, which frees its memory through the game's allocator.
struct DestroyCall {
  PPCContext* ctx;
  uint8_t* base;
};

void DestroyViaOriginal(void* user, u32 resource) {
  auto* call_info = static_cast<DestroyCall*>(user);
  PPCContext call = *call_info->ctx;
  call.r3.u32 = resource;
  D3D_DestroyResource(call, call_info->base);
}

bool ResourceRelease(PPCContext& ctx, uint8_t* base) {
  DestroyCall call_info{&ctx, base};
  ResourceDestroyer destroyer;
  destroyer.destroy = DestroyViaOriginal;
  destroyer.user = &call_info;
  ctx.r3.u64 = ReleaseResource(GuestOnly(base), ctx.r3.u32, destroyer);
  return true;
}

bool ResourceGetType(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = ResourceType(GuestOnly(base), ctx.r3.u32);
  return true;
}

bool TextureLevelCount(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = BaseTextureLevelCount(GuestOnly(base), ctx.r3.u32);
  return true;
}

bool TextureArraySize(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = ArrayTextureSize(GuestOnly(base), ctx.r3.u32);
  return true;
}

bool RenderTargetGet(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = GetRenderTarget(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
  return true;
}

bool DepthStencilSurfaceGet(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = GetDepthStencilSurface(DeviceAt(base, ctx.r3.u32));
  return true;
}

bool StreamSourceGet(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = GetStreamSource(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  return true;
}

bool ViewportGet(PPCContext& ctx, uint8_t* base) {
  GetViewport(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
  return true;
}

bool VertexFetchConstant(PPCContext& ctx, uint8_t* base) {
  SetVertexFetchConstant(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  return true;
}

bool IndexedVerticesEnd(PPCContext& ctx, uint8_t* base) {
  EndIndexedVertices(DeviceAt(base, ctx.r3.u32));
  return true;
}


bool DisplayModeGet(PPCContext& ctx, uint8_t* base) {
  GetDisplayMode(DeviceAt(base, ctx.r3.u32), ctx.r5.u32);
  return true;
}


// --- Fences -------------------------------------------------------------

// A fence wait kicks through the original CDevice::KickOff, whose hook publishes
// the recorded list and which issues the fence (the ring stays the original's).
struct KickCall {
  PPCContext* ctx;
  uint8_t* base;
};

void KickOffDevice(void* user, u32 device_va) {
  auto* kick = static_cast<KickCall*>(user);
  PPCContext call = *kick->ctx;
  call.r3.u32 = device_va;
  D3D_CDevice_KickOff(call, kick->base);
}

FenceHooks MakeFenceHooks(KickCall& kick) {
  FenceHooks hooks;
  hooks.kick = KickOffDevice;
  hooks.executor_idle = renut::native_d3d::ExecutorIdle;
  hooks.pause = renut::WaitIfTitlePaused;
  hooks.epoch = renut::native_d3d::FenceEpoch;
  hooks.wait = renut::native_d3d::FenceWait;
  hooks.user = &kick;
  return hooks;
}




// --- Resources ----------------------------------------------------------

// The recompiled functions resource memory goes through, run on a copy of the context
// of the call being served.
u32 AllocPhysicalCall(u32 size, u32 protect, u32 alignment) {
  if (!active_call.ctx)
    return 0;
  PPCContext call = *active_call.ctx;
  call.r3.u32 = 0;
  call.r4.u32 = size;
  call.r5.u32 = protect;
  call.r6.u32 = 0;
  call.r7.u32 = 0xFFFFFFFFu;
  call.r8.u32 = alignment;
  __imp__MmAllocatePhysicalMemoryEx(call, active_call.base);
  return call.r3.u32;
}

void FreePhysicalCall(u32 address) {
  if (!active_call.ctx)
    return;
  PPCContext call = *active_call.ctx;
  call.r3.u32 = 0;
  call.r4.u32 = address;
  __imp__MmFreePhysicalMemory(call, active_call.base);
}

void XMemFreeCall(u32 address, u32 attributes) {
  if (!active_call.ctx)
    return;
  PPCContext call = *active_call.ctx;
  call.r3.u32 = address;
  call.r4.u32 = attributes;
  sub_822399D8(call, active_call.base);
}

void WaitFenceCall(u32 fence) {
  if (!active_call.ctx)
    return;
  KickCall kick{active_call.ctx, active_call.base};
  BlockOnFence(DeviceAt(active_call.base, renut::native_d3d::MainDevice()), fence, false,
               MakeFenceHooks(kick));
}

// D3DDevice_IsFencePending(fence) (0x8228F650): fence 0 is never pending; the current
// fence is kicked first, as it is only issued by a KickOff, then the test.
bool IsFencePendingCall(PPCContext& ctx, uint8_t* base) {
  const u32 fence = ctx.r3.u32;
  if (!fence) {
    ctx.r3.u64 = 0;
    return true;
  }
  const Device device = DeviceAt(base, renut::native_d3d::MainDevice());
  if (!device) {
    ctx.r3.u64 = 0;
    return true;
  }
  if (fence == device.W(off::FenceTag)) {
    KickCall kick{&ctx, base};
    KickOffDevice(&kick, device.va);
  }
  ctx.r3.u64 = FencePending(device, fence) ? 1 : 0;
  return true;
}

// CDevice::BlockOnFence(device, fence, type, no kick) (D3D_CDevice_BlockOnFence).
bool CDeviceBlockOnFenceCall(PPCContext& ctx, uint8_t* base) {
  KickCall kick{&ctx, base};
  BlockOnFence(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, (ctx.r6.u32 & 0xFF) != 0, MakeFenceHooks(kick));
  return true;
}

// D3DDevice_BlockUntilIdle(device): the original kicks if the ring is past its guarantee, writes a
// cache-flush packet, waits for the current fence (CDevice::BlockOnFence, kick allowed) and then spins
// while a word at +11008 is nonzero, which nothing sets on this device. reNut on PC waits for the
// fence and nothing else.
bool BlockUntilIdleCall(PPCContext& ctx, uint8_t* base) {
  const Device device = DeviceAt(base, ctx.r3.u32);
  if (!device) return false;
  if (const u32 fence = device.W(off::FenceTag)) {
    KickCall kick{&ctx, base};
    BlockOnFence(device, fence, false, MakeFenceHooks(kick));
  }
  return true;
}

// D3DDevice_BlockOnFence(fence) (0x8228F3B0): the title's device, kick allowed.
bool BlockOnFenceCall(PPCContext& ctx, uint8_t* base) {
  if (ctx.r3.u32) {
    KickCall kick{&ctx, base};
    BlockOnFence(DeviceAt(base, renut::native_d3d::MainDevice()), ctx.r3.u32, false, MakeFenceHooks(kick));
  }
  return true;
}

bool CreateVertexBufferCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u64 = CreateVertexBuffer(ctx.r3.u32, ctx.r4.u32);
  return true;
}

bool CreateIndexBufferCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u64 = CreateIndexBuffer(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
  return true;
}

// D3DDevice_CreateTexture(Width, Height, Depth, Levels, Usage, Format, Pool, Type)
bool CreateTextureCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u64 = CreateTexture(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32,
                             ctx.r10.u32);
  return true;
}

bool CreateSurfaceCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u64 = CreateSurface(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
  return true;
}

bool LockVertexBufferCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u64 = LockVertexBuffer(ctx.r3.u32, ctx.r6.u32);
  return true;
}

bool LockIndexBufferCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u64 = LockIndexBuffer(ctx.r3.u32, ctx.r6.u32);
  return true;
}

bool LockArrayTextureCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  LockArrayTextureRect(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32);
  return true;
}

bool LockLineTextureCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  LockLineTextureRect(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32);
  return true;
}

bool LockSurfaceCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  LockSurfaceRect(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  return true;
}

bool LockVolumeCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  LockVolumeBox(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  return true;
}

bool UnlockVertexBufferCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  UnlockVertexBuffer(ctx.r3.u32);
  return true;
}

bool UnlockSurfaceCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  UnlockSurfaceRect(ctx.r3.u32);
  return true;
}

bool UnlockArrayTextureCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  UnlockArrayTextureRect(ctx.r3.u32);
  return true;
}

bool UnlockConstantBufferCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  UnlockConstantBuffer(ctx.r3.u32);
  return true;
}

bool DestroyResourceCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  DestroyResource(ctx.r3.u32);
  return true;
}

bool SurfaceDescCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  GetSurfaceDesc(ctx.r3.u32, ctx.r4.u32);
  return true;
}

bool VolumeDescCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  GetVolumeDesc(ctx.r3.u32, ctx.r4.u32);
  return true;
}

bool SurfaceLevelCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u64 = GetSurfaceLevel(ctx.r3.u32, ctx.r4.u32);
  return true;
}

bool CubeMapSurfaceCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u64 = GetCubeMapSurface(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
  return true;
}

bool VolumeLevelCall(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u64 = GetVolumeLevel(ctx.r3.u32, ctx.r4.u32);
  return true;
}

// --- Calls into the recompiled game --------------------------------------

// A call into the recompiled game on a copy of the context of the call being served.
struct GameCall {
  PPCContext* ctx;
  uint8_t* base;
};

u32 RunGame(void* user, void (*function)(PPCContext&, uint8_t*), u32 r3, u32 r4 = 0) {
  auto* game = static_cast<GameCall*>(user);
  PPCContext call = *game->ctx;
  call.r3.u32 = r3;
  call.r4.u32 = r4;
  function(call, game->base);
  return call.r3.u32;
}














// --- Shaders -------------------------------------------------------------

u32 ShaderXMemAlloc(void* user, u32 size, u32 attributes) { return RunGame(user, sub_82265B90, size, attributes); }
void ShaderXMemFree(void* user, u32 address, u32 attributes) { RunGame(user, sub_822399D8, address, attributes); }

ShaderCalls MakeShaderCalls(GameCall& game) {
  ShaderCalls calls;
  calls.xmem_alloc = ShaderXMemAlloc;
  calls.xmem_free = ShaderXMemFree;
  calls.user = &game;
  return calls;
}

// D3DVertexShader_Bind(shader, unused, declaration, strides)
bool ShaderBind(PPCContext& ctx, uint8_t* base) {
  BindVertexShader(base, ctx.r3.u32, ctx.r5.u32, ctx.r6.u32);
  return true;
}

bool ShaderSetVertex(PPCContext& ctx, uint8_t* base) {
  return SetVertexShader(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
}

bool ShaderSetPixel(PPCContext& ctx, uint8_t* base) {
  return SetPixelShader(DeviceAt(base, ctx.r3.u32), ctx.r4.u32);
}

// XGRegisterVertexShader(shader, physical) / XGRegisterPixelShader(shader, physical)
bool ShaderRegisterVertex(PPCContext& ctx, uint8_t* base) {
  RegisterVertexShader(base, ctx.r3.u32, ctx.r4.u32);
  return true;
}

bool ShaderRegisterPixel(PPCContext& ctx, uint8_t* base) {
  RegisterPixelShader(base, ctx.r3.u32, ctx.r4.u32);
  return true;
}

bool ShaderCreateVertex(PPCContext& ctx, uint8_t* base) {
  GameCall game{&ctx, base};
  u32 result = 0;
  if (!CreateVertexShader(base, ctx.r3.u32, MakeShaderCalls(game), result))
    return false;
  ctx.r3.u64 = result;
  return true;
}

bool ShaderCreatePixel(PPCContext& ctx, uint8_t* base) {
  GameCall game{&ctx, base};
  u32 result = 0;
  if (!CreatePixelShader(base, ctx.r3.u32, MakeShaderCalls(game), result))
    return false;
  ctx.r3.u64 = result;
  return true;
}

bool ShaderCreateDeclaration(PPCContext& ctx, uint8_t* base) {
  GameCall game{&ctx, base};
  ctx.r3.u64 = CreateVertexDeclaration(base, ctx.r3.u32, MakeShaderCalls(game));
  return true;
}

// SetVertexShaderConstantFN(device, start, data, count, PendingMask)
bool ShaderConstantsVertexF(PPCContext& ctx, uint8_t* base) {
  return SetVertexShaderConstantsF(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u64);
}

bool ShaderConstantsPixelF(PPCContext& ctx, uint8_t* base) {
  return SetPixelShaderConstantsF(DeviceAt(base, ctx.r3.u32), ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u64);
}

// --- Smaller device calls ------------------------------------------------

bool MiscGetDeviceCaps(PPCContext& ctx, uint8_t* base) {
  GetDeviceCaps(base, ctx.r4.u32);
  return true;
}

bool MiscGetResourceDevice(PPCContext& ctx, uint8_t* base) {
  GameCall game{&ctx, base};
  GetResourceDevice(base, RunGame(&game, __imp__KeGetCurrentProcessType, 0), ctx.r4.u32);
  return true;
}


// D3DDevice_AddRef(device) (0x8264E068) and D3DDevice_Release: the device's
// reference count is the word at +60. The original adds one and returns it. Release subtracts one and
// returns it, except on the last reference, where it tears the device down (D3D::UninitializeDevice,
// then frees the allocation at device - 4): that stays the original's, so the handler declines it.
// The count is changed atomically (the original's is not) because many threads share the device.
uint32_t* DeviceReferences(uint8_t* base, u32 device) {
  return reinterpret_cast<uint32_t*>(renut::GuestPtr(base, device + 60));
}

bool DeviceAddRef(PPCContext& ctx, uint8_t* base) {
  if (!ctx.r3.u32) return false;
  std::atomic_ref<uint32_t> references(*DeviceReferences(base, ctx.r3.u32));
  uint32_t seen = references.load(std::memory_order_relaxed), added;
  do {
    added = __builtin_bswap32(seen) + 1;
  } while (!references.compare_exchange_weak(seen, __builtin_bswap32(added), std::memory_order_relaxed));
  ctx.r3.u64 = added;
  return true;
}

bool DeviceRelease(PPCContext& ctx, uint8_t* base) {
  if (!ctx.r3.u32) return false;
  std::atomic_ref<uint32_t> references(*DeviceReferences(base, ctx.r3.u32));
  uint32_t seen = references.load(std::memory_order_relaxed), left;
  do {
    if (__builtin_bswap32(seen) <= 1) return false;  // the last reference: the original tears down
    left = __builtin_bswap32(seen) - 1;
  } while (!references.compare_exchange_weak(seen, __builtin_bswap32(left), std::memory_order_relaxed));
  ctx.r3.u64 = left;
  return true;
}

// --- Gamma --------------------------------------------------------------

// KeGetCurrentProcessType for the calling thread (see scene/swap.cpp ProcessType).
u32 CurrentProcessType(uint8_t* base, u32 pcr) {
  auto load = [&](u32 address) {
    return __builtin_bswap32(*reinterpret_cast<const uint32_t*>(renut::GuestPtr(base, address)));
  };
  if (load(pcr + 0x150)) return *renut::GuestPtr(base, pcr + 0xC);
  return *renut::GuestPtr(base, load(pcr + 0x100) + 0x73);
}

// What D3DDevice_SetGammaRamp and SetPWLGamma do with the ramp (768 big-endian words, a ramp's 3 x 256
// or a PWL's 3 x 128 {base, delta} pairs): when it differs from the device's (at +15004) the previous
// one goes to the display's pending copy (+23952) unless that is already taken (bit 31 of +23956), the
// display is told it has a new one, and the ramp is kept with bit 1 of the device's change word
// (+16708) set, which the swap acts on. The original passes the ramp through the display's curve
// first; the renderer does not use the ramp (the device only keeps it, as reNut on PC's does), so the
// caller's words are kept as they are.
bool StoreGamma(PPCContext& ctx, uint8_t* base) {
  const u32 device = ctx.r3.u32;
  if (!device || !ctx.r5.u32) return false;
  constexpr size_t kBytes = 768 * 2;
  const uint8_t* ramp = renut::GuestPtr(base, ctx.r5.u32);
  uint8_t* kept = renut::GuestPtr(base, device + 15004);
  if (std::memcmp(ramp, kept, kBytes) == 0) return true;
  auto word = [&](u32 offset) {
    return __builtin_bswap32(*reinterpret_cast<const uint32_t*>(renut::GuestPtr(base, device + offset)));
  };
  auto put = [&](u32 offset, u32 value) {
    *reinterpret_cast<uint32_t*>(renut::GuestPtr(base, device + offset)) = __builtin_bswap32(value);
  };
  if (CurrentProcessType(base, ctx.r13.u32) != 2) {
    if (const u32 pending = word(23952); pending && !(word(23956) & 0x80000000u))
      std::memcpy(renut::GuestPtr(base, pending), kept, kBytes);
    put(23956, word(23956) | 0x80000000u);
  }
  std::memcpy(kept, ramp, kBytes);
  put(16708, word(16708) | 2);
  return true;
}

// D3DDevice_DrawVerticesUP(device, primitive, vertex count, data, stride): room for
// the vertices from BeginVertices (the native front end's), then the data.
bool MiscDrawVerticesUP(PPCContext& ctx, uint8_t* base) {
  const u32 device_va = ctx.r3.u32, count = ctx.r5.u32, data = ctx.r6.u32, stride = ctx.r7.u32;
  PPCContext call = ctx;
  call.r6.u32 = stride;
  D3DDevice_BeginVertices(call, base);
  if (call.r3.u32)
    FinishVerticesUP(DeviceAt(base, device_va), call.r3.u32, data, count * stride);
  return true;
}

}  // namespace

namespace {

}  // namespace

void InitPortCallbacks() {
  SetSurfaceClipSink(RunSurfaceClip);
  GuestCalls calls;
  calls.alloc_physical = AllocPhysicalCall;
  calls.free_physical = FreePhysicalCall;
  calls.xmem_free = XMemFreeCall;
  calls.wait_fence = WaitFenceCall;
  SetGuestCalls(calls);
}

bool Handle_D3DDevice_SetGammaRamp(PPCContext& ctx, uint8_t* base) { return StoreGamma(ctx, base); }
bool Handle_D3DDevice_SetPWLGamma(PPCContext& ctx, uint8_t* base) { return StoreGamma(ctx, base); }
bool Handle_D3DDevice_BlockUntilIdle(PPCContext& ctx, uint8_t* base) { return BlockUntilIdleCall(ctx, base); }
bool Handle_D3DDevice_AddRef(PPCContext& ctx, uint8_t* base) { return DeviceAddRef(ctx, base); }
bool Handle_D3DDevice_Release(PPCContext& ctx, uint8_t* base) { return DeviceRelease(ctx, base); }
bool Handle_D3DDevice_GetDeviceCaps(PPCContext& ctx, uint8_t* base) { return MiscGetDeviceCaps(ctx, base); }
bool Handle_D3DResource_GetDevice(PPCContext& ctx, uint8_t* base) { return MiscGetResourceDevice(ctx, base); }
bool Handle_D3DDevice_DrawVerticesUP(PPCContext& ctx, uint8_t* base) { return MiscDrawVerticesUP(ctx, base); }
bool Handle_D3DVertexShader_Bind(PPCContext& ctx, uint8_t* base) { return ShaderBind(ctx, base); }
bool Handle_D3DDevice_SetVertexShader(PPCContext& ctx, uint8_t* base) { return ShaderSetVertex(ctx, base); }
bool Handle_D3DDevice_SetPixelShader(PPCContext& ctx, uint8_t* base) { return ShaderSetPixel(ctx, base); }
bool Handle_XGRegisterVertexShader(PPCContext& ctx, uint8_t* base) { return ShaderRegisterVertex(ctx, base); }
bool Handle_XGRegisterPixelShader(PPCContext& ctx, uint8_t* base) { return ShaderRegisterPixel(ctx, base); }
bool Handle_D3DDevice_CreateVertexShader(PPCContext& ctx, uint8_t* base) { return ShaderCreateVertex(ctx, base); }
bool Handle_D3DDevice_CreatePixelShader(PPCContext& ctx, uint8_t* base) { return ShaderCreatePixel(ctx, base); }
bool Handle_D3DDevice_CreateVertexDeclaration(PPCContext& ctx, uint8_t* base) { return ShaderCreateDeclaration(ctx, base); }
bool Handle_D3DDevice_SetVertexShaderConstantFN(PPCContext& ctx, uint8_t* base) { return ShaderConstantsVertexF(ctx, base); }
bool Handle_D3DDevice_SetPixelShaderConstantFN(PPCContext& ctx, uint8_t* base) { return ShaderConstantsPixelF(ctx, base); }
bool Handle_D3DDevice_IsFencePending(PPCContext& ctx, uint8_t* base) { return IsFencePendingCall(ctx, base); }
bool Handle_D3D_CDevice_BlockOnFence(PPCContext& ctx, uint8_t* base) { return CDeviceBlockOnFenceCall(ctx, base); }
bool Handle_D3DDevice_BlockOnFence(PPCContext& ctx, uint8_t* base) { return BlockOnFenceCall(ctx, base); }
bool Handle_D3DDevice_CreateVertexBuffer(PPCContext& ctx, uint8_t* base) { return CreateVertexBufferCall(ctx, base); }
bool Handle_D3DDevice_CreateIndexBuffer(PPCContext& ctx, uint8_t* base) { return CreateIndexBufferCall(ctx, base); }
bool Handle_D3DDevice_CreateTexture(PPCContext& ctx, uint8_t* base) { return CreateTextureCall(ctx, base); }
bool Handle_D3DDevice_CreateSurface(PPCContext& ctx, uint8_t* base) { return CreateSurfaceCall(ctx, base); }
bool Handle_D3DVertexBuffer_Lock(PPCContext& ctx, uint8_t* base) { return LockVertexBufferCall(ctx, base); }
bool Handle_D3DIndexBuffer_Lock(PPCContext& ctx, uint8_t* base) { return LockIndexBufferCall(ctx, base); }
bool Handle_D3DArrayTexture_LockRect(PPCContext& ctx, uint8_t* base) { return LockArrayTextureCall(ctx, base); }
bool Handle_D3DLineTexture_LockRect(PPCContext& ctx, uint8_t* base) { return LockLineTextureCall(ctx, base); }
bool Handle_D3DSurface_LockRect(PPCContext& ctx, uint8_t* base) { return LockSurfaceCall(ctx, base); }
bool Handle_D3DVolume_LockBox(PPCContext& ctx, uint8_t* base) { return LockVolumeCall(ctx, base); }
bool Handle_D3DVertexBuffer_Unlock(PPCContext& ctx, uint8_t* base) { return UnlockVertexBufferCall(ctx, base); }
bool Handle_D3DSurface_UnlockRect(PPCContext& ctx, uint8_t* base) { return UnlockSurfaceCall(ctx, base); }
bool Handle_D3DArrayTexture_UnlockRect(PPCContext& ctx, uint8_t* base) { return UnlockArrayTextureCall(ctx, base); }
bool Handle_D3DConstantBuffer_Unlock(PPCContext& ctx, uint8_t* base) { return UnlockConstantBufferCall(ctx, base); }
bool Handle_D3D_DestroyResource(PPCContext& ctx, uint8_t* base) { return DestroyResourceCall(ctx, base); }
bool Handle_D3DSurface_GetDesc(PPCContext& ctx, uint8_t* base) { return SurfaceDescCall(ctx, base); }
bool Handle_D3DVolume_GetDesc(PPCContext& ctx, uint8_t* base) { return VolumeDescCall(ctx, base); }
bool Handle_D3DTexture_GetSurfaceLevel(PPCContext& ctx, uint8_t* base) { return SurfaceLevelCall(ctx, base); }
bool Handle_D3DCubeTexture_GetCubeMapSurface(PPCContext& ctx, uint8_t* base) { return CubeMapSurfaceCall(ctx, base); }
bool Handle_D3DVolumeTexture_GetVolumeLevel(PPCContext& ctx, uint8_t* base) { return VolumeLevelCall(ctx, base); }
bool Handle_D3DResource_AddRef(PPCContext& ctx, uint8_t* base) { return ResourceAddRef(ctx, base); }
bool Handle_D3DResource_Release(PPCContext& ctx, uint8_t* base) { return ResourceRelease(ctx, base); }
bool Handle_D3DResource_GetType(PPCContext& ctx, uint8_t* base) { return ResourceGetType(ctx, base); }
bool Handle_D3DBaseTexture_GetLevelCount(PPCContext& ctx, uint8_t* base) { return TextureLevelCount(ctx, base); }
bool Handle_D3DArrayTexture_GetArraySize(PPCContext& ctx, uint8_t* base) { return TextureArraySize(ctx, base); }
bool Handle_D3DDevice_GetRenderTarget(PPCContext& ctx, uint8_t* base) { return RenderTargetGet(ctx, base); }
bool Handle_D3DDevice_GetDepthStencilSurface(PPCContext& ctx, uint8_t* base) { return DepthStencilSurfaceGet(ctx, base); }
bool Handle_D3DDevice_GetStreamSource(PPCContext& ctx, uint8_t* base) { return StreamSourceGet(ctx, base); }
bool Handle_D3DDevice_GetViewport(PPCContext& ctx, uint8_t* base) { return ViewportGet(ctx, base); }
bool Handle_D3DDevice_SetVertexFetchConstant(PPCContext& ctx, uint8_t* base) { return VertexFetchConstant(ctx, base); }
bool Handle_D3DDevice_EndIndexedVertices(PPCContext& ctx, uint8_t* base) { return IndexedVerticesEnd(ctx, base); }
bool Handle_D3DDevice_GetDisplayMode(PPCContext& ctx, uint8_t* base) { return DisplayModeGet(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ZEnable(PPCContext& ctx, uint8_t* base) { return RenderState<10>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ZFunc(PPCContext& ctx, uint8_t* base) { return RenderState<11>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ZWriteEnable(PPCContext& ctx, uint8_t* base) { return RenderState<12>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_FillMode(PPCContext& ctx, uint8_t* base) { return RenderState<13>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_CullMode(PPCContext& ctx, uint8_t* base) { return RenderState<14>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_AlphaBlendEnable(PPCContext& ctx, uint8_t* base) { return RenderState<15>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_SeparateAlphaBlendEnable(PPCContext& ctx, uint8_t* base) { return RenderState<16>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_BlendFactor(PPCContext& ctx, uint8_t* base) { return RenderState<17>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_SrcBlend(PPCContext& ctx, uint8_t* base) { return RenderState<18>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_DestBlend(PPCContext& ctx, uint8_t* base) { return RenderState<19>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_BlendOp(PPCContext& ctx, uint8_t* base) { return RenderState<20>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_SrcBlendAlpha(PPCContext& ctx, uint8_t* base) { return RenderState<21>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_DestBlendAlpha(PPCContext& ctx, uint8_t* base) { return RenderState<22>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_BlendOpAlpha(PPCContext& ctx, uint8_t* base) { return RenderState<23>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_AlphaTestEnable(PPCContext& ctx, uint8_t* base) { return RenderState<24>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_AlphaRef(PPCContext& ctx, uint8_t* base) { return RenderState<25>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_AlphaFunc(PPCContext& ctx, uint8_t* base) { return RenderState<26>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_StencilEnable(PPCContext& ctx, uint8_t* base) { return RenderState<27>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_TwoSidedStencilMode(PPCContext& ctx, uint8_t* base) { return RenderState<28>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_StencilFail(PPCContext& ctx, uint8_t* base) { return RenderState<29>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_StencilZFail(PPCContext& ctx, uint8_t* base) { return RenderState<30>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_StencilPass(PPCContext& ctx, uint8_t* base) { return RenderState<31>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_StencilFunc(PPCContext& ctx, uint8_t* base) { return RenderState<32>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_StencilRef(PPCContext& ctx, uint8_t* base) { return RenderState<33>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_StencilMask(PPCContext& ctx, uint8_t* base) { return RenderState<34>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_StencilWriteMask(PPCContext& ctx, uint8_t* base) { return RenderState<35>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_CCWStencilFail(PPCContext& ctx, uint8_t* base) { return RenderState<36>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_CCWStencilZFail(PPCContext& ctx, uint8_t* base) { return RenderState<37>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_CCWStencilPass(PPCContext& ctx, uint8_t* base) { return RenderState<38>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_CCWStencilFunc(PPCContext& ctx, uint8_t* base) { return RenderState<39>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_CCWStencilRef(PPCContext& ctx, uint8_t* base) { return RenderState<40>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_CCWStencilMask(PPCContext& ctx, uint8_t* base) { return RenderState<41>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_CCWStencilWriteMask(PPCContext& ctx, uint8_t* base) { return RenderState<42>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ClipPlaneEnable(PPCContext& ctx, uint8_t* base) { return RenderState<43>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_PointSize(PPCContext& ctx, uint8_t* base) { return RenderState<44>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_PointSizeMin(PPCContext& ctx, uint8_t* base) { return RenderState<45>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_PointSpriteEnable(PPCContext& ctx, uint8_t* base) { return RenderState<46>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_PointSizeMax(PPCContext& ctx, uint8_t* base) { return RenderState<47>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_MultiSampleAntiAlias(PPCContext& ctx, uint8_t* base) { return RenderState<48>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_MultiSampleMask(PPCContext& ctx, uint8_t* base) { return RenderState<49>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ScissorTestEnable(PPCContext& ctx, uint8_t* base) { return RenderState<50>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_SlopeScaleDepthBias(PPCContext& ctx, uint8_t* base) { return RenderState<51>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_DepthBias(PPCContext& ctx, uint8_t* base) { return RenderState<52>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ColorWriteEnable(PPCContext& ctx, uint8_t* base) { return RenderState<53>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ColorWriteEnable1(PPCContext& ctx, uint8_t* base) { return RenderState<54>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ColorWriteEnable2(PPCContext& ctx, uint8_t* base) { return RenderState<55>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ColorWriteEnable3(PPCContext& ctx, uint8_t* base) { return RenderState<56>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_TessellationMode(PPCContext& ctx, uint8_t* base) { return RenderState<57>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_MinTessellationLevel(PPCContext& ctx, uint8_t* base) { return RenderState<58>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_MaxTessellationLevel(PPCContext& ctx, uint8_t* base) { return RenderState<59>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap0(PPCContext& ctx, uint8_t* base) { return RenderState<60>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap1(PPCContext& ctx, uint8_t* base) { return RenderState<61>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap2(PPCContext& ctx, uint8_t* base) { return RenderState<62>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap3(PPCContext& ctx, uint8_t* base) { return RenderState<63>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap4(PPCContext& ctx, uint8_t* base) { return RenderState<64>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap5(PPCContext& ctx, uint8_t* base) { return RenderState<65>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap6(PPCContext& ctx, uint8_t* base) { return RenderState<66>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap7(PPCContext& ctx, uint8_t* base) { return RenderState<67>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap8(PPCContext& ctx, uint8_t* base) { return RenderState<68>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap9(PPCContext& ctx, uint8_t* base) { return RenderState<69>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap10(PPCContext& ctx, uint8_t* base) { return RenderState<70>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap11(PPCContext& ctx, uint8_t* base) { return RenderState<71>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap12(PPCContext& ctx, uint8_t* base) { return RenderState<72>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap13(PPCContext& ctx, uint8_t* base) { return RenderState<73>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap14(PPCContext& ctx, uint8_t* base) { return RenderState<74>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Wrap15(PPCContext& ctx, uint8_t* base) { return RenderState<75>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_ViewportEnable(PPCContext& ctx, uint8_t* base) { return RenderState<76>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable(PPCContext& ctx, uint8_t* base) { return RenderState<77>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable1(PPCContext& ctx, uint8_t* base) { return RenderState<78>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable2(PPCContext& ctx, uint8_t* base) { return RenderState<79>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HighPrecisionBlendEnable3(PPCContext& ctx, uint8_t* base) { return RenderState<80>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HalfPixelOffset(PPCContext& ctx, uint8_t* base) { return RenderState<81>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_PrimitiveResetEnable(PPCContext& ctx, uint8_t* base) { return RenderState<82>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_PrimitiveResetIndex(PPCContext& ctx, uint8_t* base) { return RenderState<83>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_AlphaToMaskEnable(PPCContext& ctx, uint8_t* base) { return RenderState<84>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_AlphaToMaskOffsets(PPCContext& ctx, uint8_t* base) { return RenderState<85>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_GuardBand_X(PPCContext& ctx, uint8_t* base) { return RenderState<86>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_GuardBand_Y(PPCContext& ctx, uint8_t* base) { return RenderState<87>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_DiscardBand_X(PPCContext& ctx, uint8_t* base) { return RenderState<88>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_DiscardBand_Y(PPCContext& ctx, uint8_t* base) { return RenderState<89>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HiStencilEnable(PPCContext& ctx, uint8_t* base) { return RenderState<90>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HiStencilWriteEnable(PPCContext& ctx, uint8_t* base) { return RenderState<91>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HiStencilFunc(PPCContext& ctx, uint8_t* base) { return RenderState<92>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HiStencilRef(PPCContext& ctx, uint8_t* base) { return RenderState<93>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_PresentInterval(PPCContext& ctx, uint8_t* base) { return RenderState<94>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_PresentImmediateThreshold(PPCContext& ctx, uint8_t* base) { return RenderState<95>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HiZEnable(PPCContext& ctx, uint8_t* base) { return RenderState<96>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_HiZWriteEnable(PPCContext& ctx, uint8_t* base) { return RenderState<97>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_LastPixel(PPCContext& ctx, uint8_t* base) { return RenderState<98>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_LineWidth(PPCContext& ctx, uint8_t* base) { return RenderState<99>(ctx, base); }
bool Handle_D3DDevice_SetRenderState_Buffer2Frames(PPCContext& ctx, uint8_t* base) { return RenderState<100>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_AddressU(PPCContext& ctx, uint8_t* base) { return SamplerState<0>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_AddressV(PPCContext& ctx, uint8_t* base) { return SamplerState<1>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_AddressW(PPCContext& ctx, uint8_t* base) { return SamplerState<2>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_BorderColor(PPCContext& ctx, uint8_t* base) { return SamplerState<3>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_MagFilter(PPCContext& ctx, uint8_t* base) { return SamplerState<4>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_MinFilter(PPCContext& ctx, uint8_t* base) { return SamplerState<5>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_MipFilter(PPCContext& ctx, uint8_t* base) { return SamplerState<6>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_MipMapLodBias(PPCContext& ctx, uint8_t* base) { return SamplerState<7>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_MaxMipLevel(PPCContext& ctx, uint8_t* base) { return SamplerState<8>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_MaxAnisotropy(PPCContext& ctx, uint8_t* base) { return SamplerState<9>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_MagFilterZ(PPCContext& ctx, uint8_t* base) { return SamplerState<10>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_MinFilterZ(PPCContext& ctx, uint8_t* base) { return SamplerState<11>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_SeparateZFilterEnable(PPCContext& ctx, uint8_t* base) { return SamplerState<12>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_MinMipLevel(PPCContext& ctx, uint8_t* base) { return SamplerState<13>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_TrilinearThreshold(PPCContext& ctx, uint8_t* base) { return SamplerState<14>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_AnisotropyBias(PPCContext& ctx, uint8_t* base) { return SamplerState<15>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_HGradientExpBias(PPCContext& ctx, uint8_t* base) { return SamplerState<16>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_VGradientExpBias(PPCContext& ctx, uint8_t* base) { return SamplerState<17>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_WhiteBorderColorW(PPCContext& ctx, uint8_t* base) { return SamplerState<18>(ctx, base); }
bool Handle_D3DDevice_SetSamplerState_PointBorderEnable(PPCContext& ctx, uint8_t* base) { return SamplerState<19>(ctx, base); }
bool Handle_D3DDevice_SetClipPlane(PPCContext& ctx, uint8_t* base) { return ClipPlane(ctx, base); }
bool Handle_D3DDevice_SetVertexShaderConstantB(PPCContext& ctx, uint8_t* base) { return ShaderConstants<0x2780, false>(ctx, base); }
bool Handle_D3DDevice_SetPixelShaderConstantB(PPCContext& ctx, uint8_t* base) { return ShaderConstants<0x2790, false>(ctx, base); }
bool Handle_D3DDevice_SetVertexShaderConstantI(PPCContext& ctx, uint8_t* base) { return ShaderConstants<0x27A0, true>(ctx, base); }
bool Handle_D3DDevice_SetPixelShaderConstantI(PPCContext& ctx, uint8_t* base) { return ShaderConstants<0x27E0, true>(ctx, base); }
bool Handle_D3DDevice_SetTexture(PPCContext& ctx, uint8_t* base) { return Texture(ctx, base); }
bool Handle_D3DDevice_SetTexture_Inline(PPCContext& ctx, uint8_t* base) { return Texture(ctx, base); }
bool Handle_D3DDevice_SetStreamSource(PPCContext& ctx, uint8_t* base) { return StreamSource(ctx, base); }
bool Handle_D3DDevice_SetIndices(PPCContext& ctx, uint8_t* base) { return Indices(ctx, base); }
bool Handle_D3DDevice_SetVertexDeclaration(PPCContext& ctx, uint8_t* base) { return VertexDeclaration(ctx, base); }
bool Handle_D3DDevice_SetViewport(PPCContext& ctx, uint8_t* base) { return Viewport(ctx, base); }
bool Handle_D3D_SetViewport(PPCContext& ctx, uint8_t* base) { return ViewportFloats(ctx, base); }
bool Handle_D3DDevice_SetScissorRect(PPCContext& ctx, uint8_t* base) { return ScissorRect(ctx, base); }
bool Handle_D3DDevice_SetRenderTarget(PPCContext& ctx, uint8_t* base) { return RenderTarget(ctx, base); }
bool Handle_D3DDevice_SetDepthStencilSurface(PPCContext& ctx, uint8_t* base) { return DepthStencilSurface(ctx, base); }
bool Handle_D3DDevice_SetPredication(PPCContext& ctx, uint8_t* base) { return Predication(ctx, base); }
bool Handle_D3DDevice_SetCommandBufferPredication(PPCContext& ctx, uint8_t* base) { return CommandBufferPredication(ctx, base); }
bool Handle_D3DDevice_SetShaderGPRAllocation(PPCContext& ctx, uint8_t* base) { return ShaderGPRAllocation(ctx, base); }
bool Handle_D3DDevice_SetScreenExtentQueryMode(PPCContext& ctx, uint8_t* base) { return ScreenExtentQueryMode(ctx, base); }
bool Handle_D3DDevice_FlushHiZStencil(PPCContext& ctx, uint8_t* base) { return InvalidateConstantsCall(ctx, base); }
bool Handle_D3DDevice_UnsetAll(PPCContext& ctx, uint8_t* base) { return UnsetAllCall(ctx, base); }

bool Handle_D3DDevice_GetRenderState_ZEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<10>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_ZFunc(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<11>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_ZWriteEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<12>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_FillMode(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<13>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_CullMode(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<14>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_AlphaBlendEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<15>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_SeparateAlphaBlendEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<16>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_BlendFactor(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<17>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_SrcBlend(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<18>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_DestBlend(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<19>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_BlendOp(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<20>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_SrcBlendAlpha(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<21>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_DestBlendAlpha(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<22>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_BlendOpAlpha(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<23>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_AlphaTestEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<24>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_AlphaRef(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<25>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_AlphaFunc(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<26>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_StencilEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<27>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_TwoSidedStencilMode(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<28>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_StencilFail(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<29>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_StencilZFail(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<30>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_StencilPass(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<31>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_StencilFunc(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<32>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_StencilRef(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<33>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_StencilMask(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<34>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_StencilWriteMask(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<35>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_CCWStencilFail(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<36>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_CCWStencilZFail(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<37>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_CCWStencilPass(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<38>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_CCWStencilFunc(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<39>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_CCWStencilRef(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<40>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_CCWStencilMask(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<41>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_CCWStencilWriteMask(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<42>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_ClipPlaneEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<43>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_PointSize(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<44>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_PointSizeMin(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<45>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_PointSpriteEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<46>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_PointSizeMax(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<47>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_MultiSampleAntiAlias(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<48>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_MultiSampleMask(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<49>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_ScissorTestEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<50>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_SlopeScaleDepthBias(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<51>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_DepthBias(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<52>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_ColorWriteEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<53>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_ColorWriteEnable1(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<54>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_ColorWriteEnable2(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<55>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_ColorWriteEnable3(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<56>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_TessellationMode(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<57>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_MinTessellationLevel(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<58>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_MaxTessellationLevel(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<59>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap0(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<60>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap1(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<61>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap2(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<62>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap3(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<63>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap4(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<64>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap5(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<65>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap6(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<66>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap7(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<67>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap8(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<68>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap9(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<69>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap10(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<70>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap11(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<71>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap12(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<72>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap13(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<73>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap14(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<74>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Wrap15(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<75>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_ViewportEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<76>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<77>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable1(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<78>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable2(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<79>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HighPrecisionBlendEnable3(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<80>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HalfPixelOffset(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<81>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_PrimitiveResetEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<82>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_PrimitiveResetIndex(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<83>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_AlphaToMaskEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<84>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_AlphaToMaskOffsets(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<85>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_GuardBand_X(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<86>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_GuardBand_Y(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<87>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_DiscardBand_X(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<88>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_DiscardBand_Y(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<89>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HiStencilEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<90>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HiStencilWriteEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<91>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HiStencilFunc(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<92>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HiStencilRef(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<93>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_PresentInterval(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<94>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_PresentImmediateThreshold(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<95>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HiZEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<96>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_HiZWriteEnable(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<97>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_LastPixel(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<98>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_LineWidth(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<99>(ctx, base); }
bool Handle_D3DDevice_GetRenderState_Buffer2Frames(PPCContext& ctx, uint8_t* base) { return GetRenderStateHook<100>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_AddressU(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<0>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_AddressV(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<1>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_AddressW(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<2>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_BorderColor(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<3>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_MagFilter(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<4>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_MinFilter(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<5>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_MipFilter(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<6>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_MipMapLodBias(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<7>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_MaxMipLevel(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<8>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_MaxAnisotropy(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<9>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_MagFilterZ(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<10>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_MinFilterZ(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<11>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_SeparateZFilterEnable(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<12>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_MinMipLevel(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<13>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_TrilinearThreshold(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<14>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_AnisotropyBias(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<15>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_HGradientExpBias(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<16>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_VGradientExpBias(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<17>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_WhiteBorderColorW(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<18>(ctx, base); }
bool Handle_D3DDevice_GetSamplerState_PointBorderEnable(PPCContext& ctx, uint8_t* base) { return GetSamplerStateHook<19>(ctx, base); }

bool Handle_D3D_UnlockResource(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  UnlockResource(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
  return true;
}
bool Handle_D3D_Get2DSurfaceDesc(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  Get2DSurfaceDesc(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
  return true;
}
bool Handle_D3D_Get3DSurfaceDesc(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  Get3DSurfaceDesc(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
  return true;
}
bool Handle_D3D_BlockSizeOfGpuFormat(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  BlockSizeOfGpuFormat(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32);
  return true;
}
bool Handle_D3D_GetMaxMipLevels(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u32 = MaxMipLevels(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  return true;
}
bool Handle_D3D_GetTextureDimensions(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  GetTextureDimensions(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
  return true;
}
bool Handle_D3D_AlignTextureDimensions(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  ctx.r3.u32 = AlignTextureDimensionsVa(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32,
                                        ctx.r7.u32, ctx.r8.u32, ctx.r9.u32 != 0);
  return true;
}
bool Handle_D3D_GetMipTailLevelOffsetCoords(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  auto stack_u32 = [&](u32 off) { return LoadBE32(renut::GuestPtr(base, ctx.r1.u32 + off)); };
  ctx.r3.u32 = MipTailOffsetVa(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32,
                               ctx.r8.u32, ctx.r9.u32, ctx.r10.u32, stack_u32(84), stack_u32(92));
  return true;
}
bool Handle_D3D_FindTextureSize(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  auto stack_u32 = [&](u32 off) { return LoadBE32(renut::GuestPtr(base, ctx.r1.u32 + off)); };
  // Stack slot +92 is unused in this XDK build (verified in renut_android_recomp.66.cpp).
  ctx.r3.u32 = FindTextureSizeVa(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32,
                                 ctx.r8.u32, ctx.r9.u32 != 0, ctx.r10.u32 != 0,
                                 stack_u32(84), stack_u32(100),
                                 stack_u32(108), stack_u32(116), stack_u32(124));
  return true;
}
bool Handle_D3D_SetTextureHeader(PPCContext& ctx, uint8_t* base) {
  CallScope scope(ctx, base);
  auto stack_u32 = [&](u32 off) { return LoadBE32(renut::GuestPtr(base, ctx.r1.u32 + off)); };
  SetTextureHeaderVa(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32,
                     ctx.r9.u32, ctx.r10.u32, stack_u32(84), stack_u32(92), stack_u32(100),
                     stack_u32(108), stack_u32(116), stack_u32(124));
  return true;
}

bool Handle_Visibility_UpdateObjectViews(PPCContext& ctx, uint8_t* base) {
  renut::visibility::UpdateObjectViews(ctx, base);
  return true;
}
bool Handle_Visibility_TestQueueEntry(PPCContext& ctx, uint8_t* base) {
  renut::visibility::TestQueueEntry(ctx, base);
  return true;
}
bool Handle_Visibility_QueuePart(PPCContext& ctx, uint8_t* base) {
  renut::visibility::QueuePart(ctx, base);
  return true;
}

}  // namespace renut::d3d::port
