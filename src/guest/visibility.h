#pragma once
// The game's visibility tests that are dispatched with the other named hooks (d3d/hooks/functions.h); the
// grid walk and the occlusion box test are hooked in visibility.cpp itself.
#include <cstdint>

#include <rex/ppc/context.h>

namespace renut::visibility {

// Visibility_TestQueueEntry(list, scene, entry, cell, modes, const float4* centre; f1 = radius) [0x823ACB10]:
// which of the four views see a render-queue entry.
void TestQueueEntry(PPCContext& ctx, uint8_t* base);

// Visibility_QueuePart(builder, scene, owner, holder, index, list) [0x823ABEF0]: queues one part of a model
// and tests it, unless its grid cell is seen by no view.
void QueuePart(PPCContext& ctx, uint8_t* base);

// Visibility_UpdateObjectViews(object) [0x8224B030]: which of the two views see a loose object's sphere.
void UpdateObjectViews(PPCContext& ctx, uint8_t* base);

}  // namespace renut::visibility
