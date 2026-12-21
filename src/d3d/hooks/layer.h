#pragma once
// Interception layer for the game's Direct3D (Xbox 360 XDK) entry points.
//
// Every function listed in hooks/functions.h is overridden by a REX_HOOK_RAW
// (hooks/layer.cpp makes one per entry; the recompiled definitions are weak). The native
// front end or a registered handler may take the call; otherwise the recompiled original
// runs.
#include <atomic>
#include <cstdint>
#include <string>

#include <rex/ppc/context.h>

namespace renut::d3d {

enum Function : uint32_t {
#define X(name) k##name,
#include "d3d/hooks/functions.h"
#undef X
  kFunctionCount,
};

void SetShaderDumpDirectory(std::string directory);
// The clear colour of D3DDevice_Clear / ClearF, for the renderer to show while no frame has been resolved.
void MirrorClearColor(PPCContext& ctx);
void MirrorClearColorF(PPCContext& ctx, uint8_t* base);
}  // namespace renut::d3d
