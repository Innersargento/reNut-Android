// Native implementation of the game's material binder and draw submission:
//   sub_823A9A58, sub_823A9B18, sub_823A9C38, sub_823A8CC0 and their internal helpers.
#include <cstdint>
#include <limits>

#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#include "d3d/frontend/native_d3d.h"
#include "guest/guest_mem.h"
#include "platform/settings.h"

REX_EXTERN(D3DDevice_SetPixelShader);
REX_EXTERN(D3DDevice_SetVertexShader);
REX_EXTERN(D3DDevice_SetRenderState_BlendFactor);
REX_EXTERN(D3DDevice_SetSamplerState_MaxMipLevel);
REX_EXTERN(D3DDevice_SetTexture);
REX_EXTERN(D3DDevice_SetVertexShaderConstantFN);
REX_EXTERN(D3DDevice_SetPixelShaderConstantFN);
REX_EXTERN(D3DDevice_SetStreamSource);
REX_EXTERN(D3DDevice_SetIndices);
REX_EXTERN(D3DDevice_DrawIndexedVertices);
REX_EXTERN(sub_82B681C0);  // stream sort (when wanted > stream count)

namespace renut::draw_bind {
namespace {

using guest::be16;
using guest::be32;
using guest::bes32;
using guest::Dot4;
using guest::GuestMem;
using guest::V4;

using GuestFn = void (*)(PPCContext& __restrict, uint8_t*);

constexpr uint32_t kLayerBit = 0x82D86BA0;
constexpr uint32_t kDefaultStream = 0x8213AE04;
constexpr uint64_t kTopBit = 0x8000000000000000ull;

// Binder offsets.
constexpr uint32_t kStreams = 20, kVertexShader = 24, kPixelShader = 28, kBlend = 32, kConstants = 36,
                   kTextures = 40, kBone = 44, kExclusive = 48, kExclusiveLayer = 52, kPalettes = 56,
                   kBonesPerDraw = 60, kBatchBones = 64, kBatches = 68, kTailBones = 72, kMatrices = 80,
                   kViewMatrix = 42464, kLayer = 43096, kDrawnBones = 43132, kDrawCount = 43136;

// Guest structs.
struct MaterialSetDesc {
  be32 layer_count;
  be32 layer_ids;
  be32 material_count;
  be32 materials;
};
static_assert(sizeof(MaterialSetDesc) == 16);

struct MaterialDesc {
  be32 stream0;
  be32 streams;
  be32 vertex_shader;
  be32 pixel_shader;
  be32 blend;
  be32 constants;
  be32 textures;
  be32 draws;
};
static_assert(sizeof(MaterialDesc) == 32);

struct TextureEntry {
  be32 slot;
  be16 wanted_idx;
  be16 fallback_idx;
  be32 wrap_u;
  be32 wrap_v;
};
static_assert(sizeof(TextureEntry) == 16);

struct ConstEntry {
  be32 start;
  be32 ptr;
  be32 count;
};
static_assert(sizeof(ConstEntry) == 12);

uint64_t Shr(uint64_t v, uint32_t s) { return (s & 0x40) ? 0 : v >> (s & 0x3F); }

uint64_t ConstantMask(uint32_t start, uint32_t count) {
  const uint32_t first = start >> 2;
  uint32_t shift = (((start + count - 1) >> 2) - first) & 0x7F;
  if (shift > 0x3F) shift = 0x3F;
  return Shr(uint64_t(std::numeric_limits<int64_t>::min() >> shift), first);
}

class MaterialBinder {
 public:
  MaterialBinder(PPCContext& ctx, uint8_t* base) : mem_{base}, ctx_(ctx) {}

  // sub_823A9A58
  void MaterialList(uint32_t b, uint32_t env, uint32_t pass) {
    const uint32_t list_off = pass << 3;
    uint32_t sets = mem_.Read<uint32_t>(env + 24) + list_off;
    for (uint32_t i = 0; i < mem_.Read<uint32_t>(sets + 4); ++i) {
      const uint32_t set_va = mem_.Read<uint32_t>(sets) + i * sizeof(MaterialSetDesc);
      if (Visible(b, env, set_va)) {
        const auto* set = mem_.Ptr<MaterialSetDesc>(set_va);
        for (uint32_t k = 0; k < set->material_count; ++k) {
          Material(b, env, set->materials + k * sizeof(MaterialDesc), pass);
        }
      }
      sets = mem_.Read<uint32_t>(env + 24) + list_off;
    }
  }

  // sub_823A9B18
  uint32_t Visible(uint32_t b, uint32_t env, uint32_t set_va) {
    const auto* set = mem_.Ptr<MaterialSetDesc>(set_va);
    const auto* ids = mem_.Ptr<be32>(set->layer_ids);
    if (mem_.Read<uint32_t>(b + kExclusive) != 0) {
      const uint32_t exclusive = mem_.Read<uint32_t>(b + kExclusiveLayer);
      uint32_t found = 0;
      for (uint32_t i = 0; i < set->layer_count; ++i) {
        const uint32_t id = ids[i];
        if (id == exclusive) {
          found = 1;
        } else if (id != 0xFFFFFFFFu && !LayerOn(b, env, id)) {
          return 0;
        }
      }
      return found;
    }
    if (ids[0] == 0xFFFFFFFFu) return 1;
    for (uint32_t i = 0; i < set->layer_count; ++i) {
      if (!LayerOn(b, env, ids[i])) return 0;
    }
    return 1;
  }

  // sub_823A9C38
  void Material(uint32_t b, uint32_t env, uint32_t mat_va, uint32_t pass) {
    const auto* mat = mem_.Ptr<MaterialDesc>(mat_va);
    BindIfChanged(b, kPixelShader, mat->pixel_shader,
                  [&](uint32_t v) { Call(D3DDevice_SetPixelShader, Dev(b), mem_.Read<uint32_t>(v)); });
    BindIfChanged(b, kTextures, mat->textures, [&](uint32_t v) { Textures(b, env, v); });
    BindIfChanged(b, kBlend, mat->blend, [&](uint32_t v) {
      if (int32_t(pass) == 3) Call(D3DDevice_SetRenderState_BlendFactor, Dev(b), mem_.Read<uint32_t>(v));
    });
    BindIfChanged(b, kConstants, mat->constants, [&](uint32_t v) { Constants(b, env, v); });
    BindIfChanged(b, kVertexShader, mat->vertex_shader,
                  [&](uint32_t v) { Call(D3DDevice_SetVertexShader, Dev(b), mem_.Read<uint32_t>(v)); });
    BindIfChanged(b, kStreams, mat->streams, [&](uint32_t v) { Streams(b, env, v); });

    const uint32_t s0 = mat->stream0;
    Call(D3DDevice_SetStreamSource, Dev(b), 0, mem_.Read<uint32_t>(s0), 0, mem_.Read<uint32_t>(s0 + 4), 1);
    Draws(b, env, mat->draws);
  }

  // sub_823A8CC0: transpose bone matrix (c120) and upload bone * viewProj (env's slot).
  void Bone(uint32_t b, uint32_t env, uint32_t matrices, uint32_t index) {
    if (mem_.Read<int32_t>(b + kBone) == int32_t(index)) return;
    mem_.Write<uint32_t>(b + kBone, index);

    const GuestScratch scratch(ctx_, 288);
    const uint32_t at = (index << 6) + matrices;
    V4 m[4], c[4];
    for (int i = 0; i < 4; ++i) {
      m[i] = mem_.ReadV4Aligned(at + 16 * i);
      c[i] = mem_.ReadV4Aligned(b + kViewMatrix + 16 * i);
    }
    for (int j = 0; j < 4; ++j) {
      V4 col, transposed, product;
      for (int i = 0; i < 4; ++i) {
        col.e[i] = c[i].e[j];
        transposed.e[i] = m[i].e[j];
      }
      for (int i = 0; i < 4; ++i) product.e[i] = Dot4(m[i], col);
      mem_.WriteV4Aligned(scratch.sp + 80 + 16 * j, transposed);
      mem_.WriteV4Aligned(scratch.sp + 144 + 16 * j, product);
    }
    SetVSConst(b, 120, scratch.sp + 80, 4);
    SetVSConst(b, mem_.Read<uint32_t>(mem_.Read<uint32_t>(env) + 144), scratch.sp + 144, 4);
  }

 private:
  struct GuestScratch {
    PPCContext& ctx;
    uint32_t saved_sp;
    uint32_t sp;
    GuestScratch(PPCContext& c, uint32_t bytes) : ctx(c), saved_sp(c.r1.u32), sp(c.r1.u32 - bytes) {
      ctx.r1.u32 = sp;
    }
    ~GuestScratch() { ctx.r1.u32 = saved_sp; }
  };

  uint32_t Dev(uint32_t b) const { return mem_.Read<uint32_t>(b); }

  template <typename Fn>
  void BindIfChanged(uint32_t b, uint32_t cache_offset, uint32_t next, Fn&& apply) {
    if (mem_.Read<uint32_t>(b + cache_offset) == next) return;
    apply(next);
    mem_.Write<uint32_t>(b + cache_offset, next);
  }

  bool LayerOn(uint32_t b, uint32_t env, uint32_t id) const {
    const uint32_t bits = mem_.Read<uint32_t>(((mem_.Read<uint32_t>(b + kLayer) + 2) << 2) + mem_.Read<uint32_t>(env + 4));
    return (mem_.Read<uint8_t>(kLayerBit + (id & 7)) & mem_.Read<uint8_t>(bits + (id >> 3))) != 0;
  }

  // sub_823A9E80
  void Textures(uint32_t b, uint32_t env, uint32_t set) {
    const uint32_t count = mem_.Read<uint32_t>(set);
    const auto* entries = mem_.Ptr<TextureEntry>(set + 8);
    for (uint32_t i = 0; i < count; ++i) {
      const auto& e = entries[i];
      const uint32_t slot = e.slot;
      const uint32_t dev = Dev(b);
      const auto* table = mem_.Ptr<be32>(mem_.Read<uint32_t>(mem_.Read<uint32_t>(env) + 124));
      const uint32_t wanted = table[uint16_t(e.wanted_idx)];
      const uint32_t fallback = table[uint16_t(e.fallback_idx)];

      const uint32_t word = dev + (slot + 48) * 24;
      const uint32_t wrap = ((e.wrap_u & 7) << 10) | ((e.wrap_v & 7) << 13);
      mem_.Write<uint32_t>(word, (mem_.Read<uint32_t>(word) & ~0xFC00u) | wrap);
      const uint64_t dirty_bit = Shr(kTopBit, (slot + 32) & 0xFF);
      mem_.Write<uint64_t>(dev + 24, mem_.Read<uint64_t>(dev + 24) | dirty_bit);

      const bool use_wanted = wanted != 0 && mem_.Read<uint8_t>(wanted + 48) == mem_.Read<uint8_t>(fallback + 48);
      const uint32_t texture = use_wanted ? wanted : fallback;
      Call(D3DDevice_SetSamplerState_MaxMipLevel, dev, slot, use_wanted ? 0u : 1u, texture);

      uint32_t resource;
      if (mem_.Read<uint32_t>(texture + 28) != 4) {
        resource = mem_.Read<uint32_t>(texture + 52);
      } else {
        const uint32_t frames =
            mem_.Read<uint32_t>(mem_.Read<uint32_t>(mem_.Read<uint32_t>(set + 4)) + mem_.Read<uint32_t>(env + 4) + 12);
        const uint32_t frame = mem_.Read<uint8_t>(frames + slot);
        resource = mem_.Read<uint32_t>((frame << 2) + mem_.Read<uint32_t>(texture + 52));
      }
      Call(D3DDevice_SetTexture, Dev(b), slot, resource, dirty_bit);
    }
  }

  // sub_823A9FF0
  void Constants(uint32_t b, uint32_t env, uint32_t set) {
    auto upload = [&](GuestFn fn, uint32_t count_off, uint32_t list_off, bool env_relative) {
      const uint32_t count = mem_.Read<uint32_t>(set + count_off);
      const auto* entries = mem_.Ptr<ConstEntry>(set + list_off);
      for (uint32_t i = 0; i < count; ++i) {
        const uint32_t start = entries[i].start;
        const uint32_t regs = entries[i].count;
        const uint32_t ptr = entries[i].ptr;
        const uint32_t data = env_relative ? mem_.Read<uint32_t>(ptr) + mem_.Read<uint32_t>(env + 4) : ptr;
        Call(fn, Dev(b), start, data, regs, ConstantMask(start, regs));
      }
    };
    upload(D3DDevice_SetVertexShaderConstantFN, 0, 16, false);
    upload(D3DDevice_SetVertexShaderConstantFN, 4, 112, true);
    upload(D3DDevice_SetPixelShaderConstantFN, 8, 208, false);
    upload(D3DDevice_SetPixelShaderConstantFN, 12, 304, true);
  }

  // sub_823A9D70
  void Streams(uint32_t b, uint32_t env, uint32_t set) {
    const uint32_t n = mem_.Read<uint32_t>(set + 4);
    if (n == 0) return;

    const GuestScratch scratch(ctx_, 256);
    const uint32_t order = scratch.sp + 80;
    const uint32_t values = scratch.sp + 144;
    const uint32_t sources = mem_.Read<uint32_t>(mem_.Read<uint32_t>(set + 8)) + mem_.Read<uint32_t>(env + 4);
    const uint32_t wanted = mem_.Read<uint32_t>(set);

    if (int32_t(wanted) > int32_t(n)) {
      Call(sub_82B681C0, sources, order, values, wanted, wanted);
    } else if (int32_t(n) > 0) {
      const uint32_t fallback = mem_.Read<uint32_t>(kDefaultStream);
      for (uint32_t i = 0; int32_t(i) < int32_t(n); ++i) {
        mem_.Write<uint32_t>(order + 4 * i, i);
        const uint32_t p = mem_.Read<uint32_t>(sources + 4 * i);
        mem_.Write<uint32_t>(values + 4 * i, p ? mem_.Read<uint32_t>(p) : fallback);
      }
    }

    for (uint32_t k = 1; k - 1 < n; ++k) {
      const uint32_t index = mem_.Read<uint32_t>(order + 4 * (k - 1));
      const uint32_t group = (uint32_t(uint64_t(95 - uint64_t(k)) * 21846) >> 16) + 32;
      Call(D3DDevice_SetStreamSource, Dev(b), k, mem_.Read<uint32_t>(((index + 2) << 3) + set), 0,
           mem_.Read<uint32_t>((index << 3) + set + 20), Shr(kTopBit, group & 0xFF));
    }

    const uint32_t start = mem_.Read<uint32_t>(set + 12);
    if (start != 65535) SetVSConst(b, start, values, ((n - 1) >> 2) + 1);
  }

  // sub_823AA1A0
  void Draws(uint32_t b, uint32_t env, uint32_t draw) {
    const int32_t verts = mem_.Read<int32_t>(draw + 4);
    const int32_t batches = mem_.Read<int32_t>(b + kBatches);
    const int32_t batch_bones = mem_.Read<int32_t>(b + kBatchBones);
    const int32_t tail_bones = mem_.Read<int32_t>(b + kTailBones);

    mem_.Write<uint32_t>(
        b + kDrawnBones,
        uint32_t(int64_t(mem_.Read<int32_t>(b + kBonesPerDraw)) * verts) + mem_.Read<uint32_t>(b + kDrawnBones));
    mem_.Write<uint32_t>(b + kDrawCount,
                         mem_.Read<uint32_t>(b + kDrawCount) + (tail_bones > 0 ? 1u : 0u) + uint32_t(batches));
    Call(D3DDevice_SetIndices, Dev(b), mem_.Read<uint32_t>(draw));

    if (mem_.Read<uint32_t>(b + kPalettes) == 0) {
      const bool record_motion = renut::SceneUpscaleWanted();
      const uint32_t instance = record_motion ? mem_.Read<uint32_t>(env + 4) : 0;
      for (int32_t i = 0; i < batches; ++i) {
        Bone(b, env, b + kMatrices, uint32_t(i));
        if (instance) {
          const uint64_t key = (uint64_t(instance) << 32) ^ (uint64_t(draw) << 6) ^ uint64_t(i);
          renut::native_d3d::RecordObjectMotion(mem_.base, Dev(b), key, b + kMatrices + (uint32_t(i) << 6));
        }
        DrawIndexed(b, int64_t(verts) * batch_bones);
      }
      return;
    }

    auto draw_palette_batch = [&](uint32_t first, int32_t bones) {
      if (mem_.Read<uint32_t>(b + kBone) != first) {
        mem_.Write<uint32_t>(b + kBone, first);
        uint32_t data = (first << 6) + b + kMatrices;
        for (int32_t n = bones, reg = 133; n > 0; --n, data += 64, reg += 3) SetVSConst(b, uint32_t(reg), data, 3);
      }
      DrawIndexed(b, int64_t(bones) * verts);
    };

    uint32_t first = 0;
    for (int32_t batch = 0; batch < batches; ++batch) {
      draw_palette_batch(first, batch_bones);
      first += uint32_t(batch_bones);
    }
    if (tail_bones > 0) draw_palette_batch(first, tail_bones);
  }

  void SetVSConst(uint32_t b, uint32_t reg, uint32_t data, uint32_t count) {
    Call(D3DDevice_SetVertexShaderConstantFN, Dev(b), reg, data, count, ConstantMask(reg, count));
  }

  void DrawIndexed(uint32_t b, int64_t index_count) {
    Call(D3DDevice_DrawIndexedVertices, Dev(b), 4, 0, 0, uint64_t(index_count));
  }

  void Call(GuestFn fn, uint64_t r3, uint64_t r4 = 0, uint64_t r5 = 0, uint64_t r6 = 0, uint64_t r7 = 0,
            uint64_t r8 = 0) {
    ctx_.r3.u64 = r3;
    ctx_.r4.u64 = r4;
    ctx_.r5.u64 = r5;
    ctx_.r6.u64 = r6;
    ctx_.r7.u64 = r7;
    ctx_.r8.u64 = r8;
    fn(ctx_, mem_.base);
  }

  GuestMem mem_;
  PPCContext& ctx_;
};

}  // namespace
}  // namespace renut::draw_bind

using namespace renut::draw_bind;

REX_HOOK_RAW(sub_823A9A58) { MaterialBinder(ctx, base).MaterialList(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32); }
REX_HOOK_RAW(sub_823A9B18) { ctx.r3.u64 = MaterialBinder(ctx, base).Visible(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32); }
REX_HOOK_RAW(sub_823A9C38) { MaterialBinder(ctx, base).Material(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32); }
REX_HOOK_RAW(sub_823A8CC0) { MaterialBinder(ctx, base).Bone(ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32); }
