// Native implementations of the game's visibility pass hooks (named in config/renut_gpu_hooks.toml):
//   - Visibility_TestOcclusionBox: software-occlusion box test against the 192x96 depth buffer (24x12 tiles of 8x8)
//   - Visibility_WalkGrid: visibility grid walk, cell lookup, render-queue allocation, and frustum culling
//   - Visibility_TestQueueEntry: frustum, small-object and occlusion tests of one render-queue entry
//   - Visibility_UpdateObjectViews: the views that see a loose object's sphere
//   - Visibility_QueuePart: render-queue entry of one part of a model
#include <algorithm>
#include <bit>
#include <climits>
#include <cmath>
#include <cstdint>

#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#include "guest/guest_mem.h"
#include "guest/visibility.h"

REX_EXTERN(Visibility_FindGridCell);  // the grid cell that holds a box
REX_EXTERN(Visibility_TestOcclusionBox);  // the occlusion box test, hooked below
REX_EXTERN(Visibility_GetObjectSphere);  // a loose object's bounding sphere

namespace renut::visibility {
namespace {

using guest::be32;
using guest::bef32;
using guest::bes32;
using guest::Dot3;
using guest::Dot4;
using guest::GuestMem;
using guest::MulAdd;
using guest::Splat;
using guest::V4;

constexpr uint32_t kNone = 0xFFFFFFFFu;

// Static guest addresses.
constexpr uint32_t kCornerTable = 0x82FAE3E0;
constexpr uint32_t kProjectOffset = 0x82FB3700;
constexpr uint32_t kProjectScale = 0x82FB3710;
constexpr uint32_t kProjectFlags = 0x82FB3720;
constexpr uint32_t kMinStart = 0x82000C9C;
constexpr uint32_t kMaxStart = 0x82000D20;
constexpr uint32_t kNearW = 0x82000D0C;
constexpr uint32_t kZFloor = 0x82000D18;
constexpr uint32_t kZCeiling = 0x8212A5AC;
constexpr uint32_t kHalf = 0x82000C74;
constexpr uint32_t kScreenFactor = 0x82000AE0;
constexpr uint32_t kGlobals = 0x82E5E2D4;        // +4 occlusion on, +12 small-object cull on, +16 limit
constexpr uint32_t kNoCellRecord = 0x82E5E660;
constexpr uint32_t kNodeTail = 0x8212B830;
constexpr uint32_t kFrustumSelect = 0x8212B610;  // Visibility_TestQueueEntryBox v126
constexpr uint32_t kFrustumBase = 0x82FAE330;    // Visibility_TestQueueEntryBox v127
// The two views loose objects are tested against: a flag word each at +16, then 168 bytes a view from +24,
// its six planes (a, b, c, d) from +72.
constexpr uint32_t kObjectViews = 0x82FAB198;
constexpr uint32_t kIdentity = 0x82FAE290;       // the matrix a part is queued with

// Occlusion buffer dimensions.
constexpr int kBufferWidth = 192;
constexpr int kBufferHeight = 96;
constexpr int kTilesX = kBufferWidth / 8;
constexpr int kTilesY = kBufferHeight / 8;
constexpr uint32_t kTileBytes = 8 + 8 * 8 * 4;  // nearest, farthest, then 8x8 depths

constexpr uint32_t kRendererRows = 128;
constexpr uint32_t kRendererCamera = 192;
constexpr uint32_t kRendererTiles = 208;

// Scene & pool offsets.
constexpr uint32_t kPoolNodes = 0x140000;
constexpr uint32_t kPoolBlocks = 0x140004;
constexpr uint32_t kSceneCamera = 64;
constexpr uint32_t kSceneViews = 96;
constexpr uint32_t kViewBytes = 272;
constexpr uint32_t kSceneGrids = 1188;
constexpr uint32_t kSceneOcclusion = 23732;
constexpr uint32_t kSceneRenderer = 23736;

// Node flags (+32).
constexpr uint32_t kFlagRecell = 0x80000000;
constexpr uint32_t kFlagWalkOwner = 0x40000000;
constexpr uint32_t kFlagParts = 0x20000000;
constexpr uint32_t kFlagSkip = 0x18000000;
constexpr uint32_t kFlagMark = 0x04000000;

constexpr int kFaces[6][4] = {{0, 1, 2, 4}, {1, 5, 4, 7}, {5, 3, 7, 6},
                              {3, 0, 6, 2}, {2, 4, 6, 7}, {1, 0, 5, 3}};

// Guest layouts.
struct GridDesc {
  bef32 origin[3];
  uint32_t pad0;
  uint32_t pad1[4];
  bef32 cell_size[3];
  uint32_t pad2;
  bef32 inv_cell_size[4];
  bef32 margin;
  bes32 dims[3];
  be32 records;
};
static_assert(sizeof(GridDesc) == 84);

struct VisGlobals {
  be32 pad0;
  be32 occlusion_on;
  be32 pad1;
  be32 small_cull_on;
  bef32 small_cull_limit;
};

// Recompiled rounding helpers.
float Min(float a, float b) { return a < b ? a : b; }
float Max(float a, float b) { return a > b ? a : b; }
double Fsel(double a, double b, double c) { return a >= 0.0 ? b : c; }

int32_t Fctiwz(double d) {
  if (std::isnan(d)) return INT32_MIN;
  if (d >= double(INT32_MAX)) return INT32_MAX;
  if (d <= double(INT32_MIN)) return INT32_MIN;
  return static_cast<int32_t>(d);
}

bool ProjectionReady(GuestMem mem) { return (mem.Read<uint32_t>(kProjectFlags) & 3) == 3; }

// ---------------------------------------------------------------------------
// Software occlusion box test (Visibility_TestOcclusionBox)
// ---------------------------------------------------------------------------

struct ProjectParams {
  V4 scale;
  V4 offset;
  float near_w;
  float z_floor;
  float z_ceiling;
};

void AccumulateBounds(V4& lo, V4& hi, const V4& v) {
  for (int i = 0; i < 4; ++i) {
    lo.e[i] = Min(lo.e[i], v.e[i]);
    hi.e[i] = Max(hi.e[i], v.e[i]);
  }
}

void Project(const ProjectParams& k, V4* pts, int count) {
  for (int i = 0; i < count; ++i) {
    const float inv_w = static_cast<float>(double(k.near_w) / double(pts[i].e[3]));
    pts[i] = MulAdd(pts[i] * inv_w, k.scale, k.offset);
  }
  for (int i = 0; i < count; ++i) {
    double z = Fsel(pts[i].e[2], pts[i].e[2], k.z_floor);
    const double over = static_cast<float>(z - double(k.z_ceiling));
    pts[i].e[2] = static_cast<float>(Fsel(over, k.z_ceiling, z));
  }
}

int ClipNear(float near_w, const V4* src, int count, V4* dst) {
  int out = 0;
  for (int i = 0; i < count; ++i) {
    const V4& cur = src[i];
    const V4& next = src[(i + 1) % count];
    const bool cur_in = !(cur.e[3] < near_w);
    const bool next_in = !(next.e[3] < near_w);
    if (cur_in != next_in) {
      const float t = static_cast<float>(double(cur.e[3] - near_w) / double(cur.e[3] - next.e[3]));
      dst[out++] = MulAdd(next - cur, t, cur);
    }
    if (next_in) dst[out++] = next;
  }
  return out;
}

uint32_t TestBuffer(GuestMem mem, uint32_t renderer, const V4& lo, const V4& hi, float round_up, float z_floor) {
  const int x0 = std::clamp(Fctiwz(lo.e[0]), 0, kBufferWidth);
  const int y0 = std::clamp(Fctiwz(lo.e[1]), 0, kBufferHeight);
  const int x1 = std::clamp(Fctiwz(hi.e[0] + round_up), 0, kBufferWidth);
  const int y1 = std::clamp(Fctiwz(hi.e[1] + round_up), 0, kBufferHeight);
  const uint32_t z = std::bit_cast<uint32_t>(static_cast<float>(Fsel(lo.e[2], lo.e[2], z_floor)));

  const int tx0 = x0 >> 3;
  const int ty0 = y0 >> 3;
  const int tx1 = std::clamp(x1 >> 3, 0, kTilesX - 1);
  const int ty1 = std::clamp(y1 >> 3, 0, kTilesY - 1);
  const uint32_t tiles = mem.Read<uint32_t>(renderer + kRendererTiles);

  for (int ty = ty0; ty <= ty1; ++ty) {
    for (int tx = tx0; tx <= tx1; ++tx) {
      const uint32_t tile = tiles + uint32_t(ty * kTilesX + tx) * kTileBytes;
      if (mem.Read<uint32_t>(tile) >= z) return 1;      // the whole tile is behind the box
      if (mem.Read<uint32_t>(tile + 4) < z) continue;   // the whole tile hides it

      const int px0 = std::clamp(x0 - tx * 8, 0, 8);
      const int px1 = std::clamp(x1 - tx * 8, 0, 8);
      const int py0 = std::clamp(y0 - ty * 8, 0, 8);
      const int py1 = std::clamp(y1 - ty * 8, 0, 8);
      // The original scans px1 - px0 pixels from the tile's column 0; the box's own columns are tested here.
      for (int py = py0; py < py1; ++py) {
        const uint32_t row = tile + 8 + uint32_t(py) * 32;
        for (int px = px0; px < px1; ++px) {
          if (mem.Read<uint32_t>(row + uint32_t(px) * 4) >= z) return 1;
        }
      }
    }
  }
  return 0;
}

bool QueryBox(GuestMem mem, uint32_t renderer, const V4& box_min, const V4& box_max, uint32_t& result) {
  if (!ProjectionReady(mem)) return false;

  bool camera_inside = true;
  for (int axis = 0; axis < 3 && camera_inside; ++axis) {
    const float cam = mem.Read<float>(renderer + kRendererCamera + 4 * axis);
    camera_inside = !(cam < box_min.e[axis]) && !(cam > box_max.e[axis]);
  }
  if (camera_inside) {
    result = 1;
    return true;
  }

  const ProjectParams params{
      .scale = mem.ReadV4Aligned(kProjectScale),
      .offset = mem.ReadV4Aligned(kProjectOffset),
      .near_w = mem.Read<float>(kNearW),
      .z_floor = mem.Read<float>(kZFloor),
      .z_ceiling = mem.Read<float>(kZCeiling),
  };

  V4 rows[4];
  for (int r = 0; r < 4; ++r) rows[r] = mem.ReadV4(renderer + kRendererRows + 16 * r);

  const V4 extent = box_max - box_min;
  V4 corners[8];
  bool behind = false;
  for (int c = 0; c < 8; ++c) {
    const V4 p = MulAdd(mem.ReadV4Aligned(kCornerTable + 16 * c), extent, box_min);
    V4 v = MulAdd(rows[2], p.e[2], rows[3]);
    v = MulAdd(p.e[1], rows[1], v);
    corners[c] = MulAdd(p.e[0], rows[0], v);
    behind |= (std::bit_cast<uint32_t>(corners[c].e[3]) >> 31) != 0;
  }

  V4 lo = Splat(mem.Read<float>(kMinStart));
  V4 hi = Splat(mem.Read<float>(kMaxStart));
  if (!behind) {
    Project(params, corners, 8);
    for (const V4& c : corners) AccumulateBounds(lo, hi, c);
  } else {
    for (const auto& face : kFaces) {
      const V4 quad[4] = {corners[face[0]], corners[face[1]], corners[face[2]], corners[face[3]]};
      V4 clipped[8];
      const int n = ClipNear(params.near_w, quad, 4, clipped);
      Project(params, clipped, n);
      for (int i = 0; i < n; ++i) AccumulateBounds(lo, hi, clipped[i]);
    }
  }

  result = TestBuffer(mem, renderer, lo, hi, mem.Read<float>(kHalf), params.z_floor);
  return true;
}

// ---------------------------------------------------------------------------
// Sphere against six planes, shared by the tests below
// ---------------------------------------------------------------------------

// The point the planes are dotted with: the centre, with the lanes `mask` sets taken from the game's constant.
V4 PlanePoint(GuestMem mem, const uint32_t (&mask)[4], const V4& centre) {
  const V4 select = mem.ReadV4Aligned(kFrustumSelect);
  V4 point;
  for (int i = 0; i < 4; ++i) {
    point.e[i] = std::bit_cast<float>((mask[i] & std::bit_cast<uint32_t>(select.e[i])) |
                                      (~mask[i] & std::bit_cast<uint32_t>(centre.e[i])));
  }
  return point;
}

// The guest's test as it is: the planes' "outside" masks are ORed into a constant, and the sphere is in when
// the result still equals that constant.
template <typename Plane>
bool SphereInside(GuestMem mem, const V4& point, float radius, Plane&& plane) {
  const V4 start = mem.ReadV4Aligned(kFrustumBase);
  uint32_t hit = 0;
  for (uint32_t k = 0; k < 6; ++k) {
    if (Dot4(point, plane(k)) > radius) {
      hit = ~0u;
      break;
    }
  }
  bool inside = true;
  for (int i = 0; i < 4; ++i) {
    const uint32_t s = std::bit_cast<uint32_t>(start.e[i]);
    inside = inside && ((s | hit) == s);
  }
  return inside;
}

// False when the box is wholly outside one of the planes; `w` is the plane point's fourth lane. A box with
// its corners out of order says nothing.
bool BoxInside(GuestMem mem, uint32_t planes, const V4& box_min, const V4& box_max, float w) {
  if (!(box_min.e[0] <= box_max.e[0] && box_min.e[1] <= box_max.e[1] && box_min.e[2] <= box_max.e[2])) return true;
  for (uint32_t k = 0; k < 6; ++k) {
    const V4 p = mem.ReadV4Aligned(planes + 16 * k);
    const float nx = p.e[0] >= 0.0f ? box_min.e[0] : box_max.e[0];
    const float ny = p.e[1] >= 0.0f ? box_min.e[1] : box_max.e[1];
    const float nz = p.e[2] >= 0.0f ? box_min.e[2] : box_max.e[2];
    if (p.e[0] * nx + p.e[1] * ny + p.e[2] * nz + p.e[3] * w > 0.0f) return false;
  }
  return true;
}

// v67, the callers' lane mask: host lanes are guest elements reversed.
void LaneMask(const PPCContext& ctx, uint32_t (&mask)[4]) {
  for (int i = 0; i < 4; ++i) mask[i] = ctx.v67.u32[3 - i];
}

// ---------------------------------------------------------------------------
// Visibility grid walk & frustum test (Visibility_WalkGrid)
// ---------------------------------------------------------------------------

struct WalkArgs {
  uint32_t builder;
  uint32_t scene;
  uint32_t list;
  uint32_t level;
  V4 rows[4];
  uint32_t select_mask[4];  // caller's v67
  V4 cell_floor;            // caller's v77
};

// ---------------------------------------------------------------------------
// The render queue, shared by the grid walk and Visibility_QueuePart
// ---------------------------------------------------------------------------

// The four views' modes of a grid cell.
uint32_t VisibilityRecord(GuestMem mem, uint32_t scene, uint32_t cell) {
  if (cell == kNone) return kNoCellRecord;
  const auto* grid = mem.Ptr<GridDesc>(mem.Read<uint32_t>(scene + kSceneGrids + ((cell >> 24) & 0xFF) * 4));
  uint32_t idx = uint32_t(grid->dims[1] * int32_t(cell & 0xFF)) + ((cell >> 8) & 0xFF);
  idx = uint32_t(int32_t(idx) * grid->dims[0]) + ((cell >> 16) & 0xFF);
  return grid->records + (idx << 4);
}

uint32_t AllocBlock(GuestMem mem, uint32_t pool) {
  const uint32_t n = mem.Read<uint32_t>(pool + kPoolBlocks);
  mem.Write<uint32_t>(pool + kPoolBlocks, n + 1);
  return pool + ((n + 12288) << 6);
}

// A cleared queue node with its first block (Visibility_AllocQueueNode).
uint32_t AllocQueueNode(GuestMem mem, uint32_t pool) {
  const uint32_t n = mem.Read<uint32_t>(pool + kPoolNodes);
  mem.Write<uint32_t>(pool + kPoolNodes, n + 1);
  const uint32_t q = pool + n * 96;
  mem.Zero(q, 96);
  const uint32_t block = AllocBlock(mem, pool);
  mem.Write<uint32_t>(q + 4, block);
  mem.Write<uint32_t>(q + 8, block);
  mem.Write<uint32_t>(q + 12, 1);
  mem.Write<uint32_t>(q + 80, kNone);
  return q;
}

// Appends node `q` to the builder's queue `list`, seen by all four views until tested.
uint32_t Enqueue(GuestMem mem, uint32_t builder, uint32_t list, uint32_t q) {
  const uint32_t count_va = builder + (list + 2) * 4;
  const uint32_t count = mem.Read<uint32_t>(count_va);
  const uint32_t entry = mem.Read<uint32_t>(builder + (list + 4) * 4) + count * 28;
  mem.Write<uint32_t>(entry, q);
  for (uint32_t off = 4; off <= 16; off += 4) mem.Write<uint32_t>(entry + off, 1);
  mem.Write<uint16_t>(entry + 20, 0);
  mem.Write<uint32_t>(count_va, count + 1);
  return entry;
}

class GridWalker {
 public:
  GridWalker(GuestMem mem, const WalkArgs& args)
      : mem_(mem),
        args_(args),
        globals_(mem.Ptr<VisGlobals>(kGlobals)),
        half_(mem.Read<float>(kHalf)),
        z_floor_(mem.Read<float>(kZFloor)) {}

  void Walk(uint32_t node) {
    const uint32_t flags = mem_.Read<uint32_t>(node + 32);
    if (flags & kFlagSkip) return;

    if (mem_.Read<uint32_t>(node + 24) != 0) {
      const V4 p = mem_.ReadV4Aligned(node + 48);
      V4 v = MulAdd(args_.rows[2], p.e[2], args_.rows[3]);
      v = MulAdd(p.e[1], args_.rows[1], v);
      v = MulAdd(p.e[0], args_.rows[0], v);
      if (std::fabs(v.e[2]) < mem_.Read<float>(node + 64)) {
        for (int32_t i = 0;; ++i) {
          const uint32_t first = mem_.Read<uint32_t>(node + 24);
          const int32_t count = first ? (int32_t(mem_.Read<uint32_t>(node + 28) - first) >> 2) + 1 : 0;
          if (i >= count) return;
          Walk(mem_.Read<uint32_t>(first + 4 * uint32_t(i)));
        }
      }
    }

    VisitLeaf(node, flags);
  }

 private:
  void VisitLeaf(uint32_t node, uint32_t flags) {
    const uint32_t level = args_.level;
    const V4 box_min = mem_.ReadV4Aligned(node + (level + 8) * 16);
    const V4 box_max = mem_.ReadV4Aligned(node + (level + 10) * 16);
    const V4 centre = mem_.ReadV4Aligned(node + (level + 5) * 16);
    const float radius = mem_.Read<float>(node + (level + 28) * 4);

    uint32_t cell = mem_.Read<uint32_t>(node + 36);
    if (cell == kNone || (flags & kFlagRecell)) {
      cell = FindCell(box_max - box_min, (box_min + box_max) * half_);
      mem_.Write<uint32_t>(node + 36, cell);
    }

    const uint32_t record = VisibilityRecord(mem_, args_.scene, cell);
    if (MaySee(record, centre, radius)) {
      if (mem_.Read<uint32_t>(node + 32) & kFlagParts) {
        QueueParts(node, record);
      } else {
        QueueSingle(node, cell, record, box_min, box_max, centre, radius);
      }
    }

    if (mem_.Read<uint32_t>(node + 32) & kFlagWalkOwner) {
      const uint32_t owner = mem_.Read<uint32_t>(node);
      const int32_t count = mem_.Read<int32_t>(owner + 124);
      for (int32_t i = 0; i < count; ++i) {
        Walk(mem_.Read<uint32_t>(mem_.Read<uint32_t>(owner + 120) + 4 * uint32_t(i)));
      }
    }
  }

  bool MaySee(uint32_t record, const V4& centre, float radius) const {
    if (mem_.Read<uint32_t>(record) || mem_.Read<uint32_t>(record + 4) || mem_.Read<uint32_t>(record + 12)) {
      return true;
    }
    if (!mem_.Read<uint32_t>(record + 8)) return false;
    if (!globals_->small_cull_on) return true;

    const V4 d = mem_.ReadV4Aligned(args_.scene + kSceneCamera) - centre;
    const float dist2 = Dot3(d, d);
    float size = static_cast<float>(double(radius) / double(dist2));
    size = static_cast<float>(double(size) * double(radius));
    size = static_cast<float>(double(size) * double(mem_.Read<float>(kScreenFactor)));
    return !(size < globals_->small_cull_limit);
  }

  void WriteTranslation(uint32_t block, const V4& p) {
    mem_.WriteV4Aligned(block + 0, {{1.0f, 0.0f, 0.0f, 0.0f}});
    mem_.WriteV4Aligned(block + 16, {{0.0f, 1.0f, 0.0f, 0.0f}});
    mem_.WriteV4Aligned(block + 32, {{0.0f, 0.0f, 1.0f, 0.0f}});
    mem_.WriteV4Aligned(block + 48, {{p.e[0], p.e[1], p.e[2], 1.0f}});
  }

  void FillQueueNode(uint32_t node, uint32_t q, uint32_t block, uint32_t first, float radius, const V4& centre,
                     uint32_t flags_or) {
    mem_.Write<uint32_t>(q + 0, mem_.Read<uint32_t>(node));
    mem_.Write<uint32_t>(q + 4, first);
    mem_.Write<uint32_t>(q + 8, block);
    mem_.Write<uint32_t>(
        q + 12, uint32_t((int32_t(mem_.Read<uint32_t>(node + 8) - mem_.Read<uint32_t>(node + 4)) >> 6) + 1));
    mem_.WriteV4Aligned(q + 16, centre);
    mem_.Write<float>(q + 32, radius);
    for (uint32_t off = 0; off < 16; off += 4) mem_.Write<uint32_t>(q + 48 + off, mem_.Read<uint32_t>(kNodeTail + off));
    if (mem_.Read<uint32_t>(node + 32) & kFlagMark) flags_or |= 0x100;
    mem_.Write<uint32_t>(q + 84, mem_.Read<uint32_t>(q + 84) | flags_or);
    mem_.Write<uint32_t>(q + 88, mem_.Read<uint32_t>(q + 88) | flags_or);
  }

  void QueueSingle(uint32_t node, uint32_t cell, uint32_t record, const V4& box_min, const V4& box_max,
                   const V4& centre, float radius) {
    const uint32_t pool = mem_.Read<uint32_t>(args_.builder);
    const uint32_t q = AllocQueueNode(mem_, pool);
    const uint32_t block = AllocBlock(mem_, pool);
    FillQueueNode(node, q, block, mem_.Read<uint32_t>(node + 4), radius, centre, 0x4000);
    WriteTranslation(block, mem_.ReadV4Aligned(node + 48));
    TestFrustum(Enqueue(mem_, args_.builder, args_.list, q), cell, record, centre, radius, box_min, box_max);
  }

  void QueueParts(uint32_t node, uint32_t record) {
    const uint32_t pool = mem_.Read<uint32_t>(args_.builder);
    const uint32_t first = mem_.Read<uint32_t>(node + 4);
    const uint32_t holder = mem_.Read<uint32_t>(node) + 316;
    const uint32_t block = AllocBlock(mem_, pool);
    WriteTranslation(block, mem_.ReadV4Aligned(node + 48));

    for (int32_t i = 0;; ++i) {
      const uint32_t list = mem_.Read<uint32_t>(holder + 12);
      if (i >= (list ? mem_.Read<int32_t>(list) : 0)) return;
      const uint32_t part = mem_.Read<uint32_t>(list + 4) + uint32_t(i) * 64;
      const V4 box_min = mem_.ReadV4Aligned(part + 0);
      const V4 box_max = mem_.ReadV4Aligned(part + 16);
      const V4 centre = mem_.ReadV4Aligned(part + 32);
      const float radius = mem_.Read<float>(part + 48);
      uint32_t cell = mem_.Read<uint32_t>(part + 52);
      const uint32_t lod = mem_.Read<uint32_t>(part + 56);
      if (cell == kNone) {
        cell = FindCell(box_max - box_min, (box_min + box_max) * half_);
        mem_.Write<uint32_t>(part + 52, cell);
      }
      const uint32_t q = AllocQueueNode(mem_, pool);
      FillQueueNode(node, q, block, first, radius, centre, 0x14000);
      mem_.Write<uint32_t>(q + 80, lod);
      TestFrustum(Enqueue(mem_, args_.builder, args_.list, q), cell, record, centre, radius, box_min, box_max);
    }
  }

  void TestFrustum(uint32_t entry, uint32_t cell, uint32_t modes, const V4& centre, float radius, const V4& box_min,
                   const V4& box_max) {
    mem_.Write<uint32_t>(entry + 24, cell);
    const uint32_t occlusion_on = globals_->occlusion_on;
    const V4 c = PlanePoint(mem_, args_.select_mask, centre);

    for (uint32_t view = 0; view < 4; ++view) {
      const int32_t mode = mem_.Read<int32_t>(modes + 4 * view);
      uint32_t out = 0;
      if (mode != 0) {
        bool inside = true;
        if (mode != 2) {
          const uint32_t planes = args_.scene + kSceneViews + view * kViewBytes;
          inside = SphereInside(mem_, c, radius, [&](uint32_t k) { return mem_.ReadV4Aligned(planes + 16 * k); });
          // The box, after the sphere.
          inside = inside && BoxInside(mem_, planes, box_min, box_max, c.e[3]);
        }
        if (inside) {
          if (view == 2 && mem_.Read<uint32_t>(args_.scene + kSceneOcclusion) && occlusion_on) {
            uint32_t seen = 1;
            QueryBox(mem_, mem_.Read<uint32_t>(args_.scene + kSceneRenderer), box_min, box_max, seen);
            out = seen != 0;
          } else {
            out = 1;
          }
        }
      }
      mem_.Write<uint32_t>(entry + 4 + 4 * view, out);
    }
  }

  uint32_t FindCell(const V4& extent, const V4& centre) const {
    for (uint32_t g = 0; g < 3; ++g) {
      const uint32_t grid = mem_.Read<uint32_t>(args_.scene + kSceneGrids + 4 * g);
      int32_t x, y, z;
      if (GridHoldsBox(grid, extent, centre, x, y, z)) {
        return (g << 24) | ((uint32_t(x) & 0xFF) << 16) | ((uint32_t(y) & 0xFF) << 8) | (uint32_t(z) & 0xFF);
      }
    }
    return kNone;
  }

  bool GridHoldsBox(uint32_t grid_va, const V4& extent, const V4& centre, int32_t& x, int32_t& y, int32_t& z) const {
    const V4 lo = centre - extent * half_;
    const V4 hi = MulAdd(extent, half_, centre);
    GridCoords(grid_va, centre, x, y, z);

    const auto* grid = mem_.Ptr<GridDesc>(grid_va);
    const double margin = grid->margin;
    const int32_t coords[3] = {x, y, z};
    for (int a = 0; a < 3; ++a) {
      const double size = grid->cell_size[a];
      const double origin = grid->origin[a];
      const float cell_lo = static_cast<float>(std::fma(static_cast<float>(double(coords[a]) - margin), size, origin));
      const float cell_hi =
          static_cast<float>(std::fma(static_cast<float>(double(coords[a] + 1) + margin), size, origin));
      if (lo.e[a] < cell_lo || lo.e[a] > cell_hi || hi.e[a] < cell_lo || hi.e[a] > cell_hi) return false;
    }
    return true;
  }

  void GridCoords(uint32_t grid_va, const V4& p, int32_t& x, int32_t& y, int32_t& z) const {
    const auto* grid = mem_.Ptr<GridDesc>(grid_va);
    V4 v = (p - mem_.ReadV4Aligned(grid_va)) * mem_.ReadV4Aligned(grid_va + 48);
    const float limit[4] = {float(grid->dims[0] - 1), float(grid->dims[1] - 1), float(grid->dims[2] - 1), z_floor_};
    for (int i = 0; i < 4; ++i) v.e[i] = Max(Min(std::floor(v.e[i]), limit[i]), args_.cell_floor.e[i]);
    x = Fctiwz(v.e[0]);
    y = Fctiwz(v.e[1]);
    z = Fctiwz(v.e[2]);
  }

  GuestMem mem_;
  const WalkArgs& args_;
  const VisGlobals* globals_;
  float half_;
  float z_floor_;
};

V4 PairToV4(uint64_t hi, uint64_t lo) {
  return {{std::bit_cast<float>(uint32_t(hi >> 32)), std::bit_cast<float>(uint32_t(hi)),
           std::bit_cast<float>(uint32_t(lo >> 32)), std::bit_cast<float>(uint32_t(lo))}};
}

struct Box {
  V4 lo, hi;
};

// Visibility_TestQueueEntry; `box` is the entry's own, when the caller has it. The game's test has only the
// sphere, and asks the occluders with the cube around it, far larger than a flat or long part.
void TestEntry(PPCContext& ctx, uint8_t* base, const Box* box) {
  const GuestMem mem{base};
  if (box && !(box->lo.e[0] <= box->hi.e[0] && box->lo.e[1] <= box->hi.e[1] && box->lo.e[2] <= box->hi.e[2])) {
    box = nullptr;
  }
  const uint32_t scene = ctx.r4.u32, entry = ctx.r5.u32, modes = ctx.r7.u32, centre_va = ctx.r8.u32;
  const float radius = static_cast<float>(ctx.f1.f64);
  const auto* globals = mem.Ptr<VisGlobals>(kGlobals);
  const uint32_t occlusion_on = globals->occlusion_on, small_cull_on = globals->small_cull_on;
  const float small_cull_limit = globals->small_cull_limit;
  const float screen_factor = mem.Read<float>(kScreenFactor);
  uint32_t mask[4];
  LaneMask(ctx, mask);

  mem.Write<uint32_t>(entry + 24, ctx.r6.u32);  // the cell

  // Is a box seen past the occluders?
  auto query = [&](const V4& lo, const V4& hi) -> uint32_t {
    const uint32_t sp = ctx.r1.u32;
    ctx.r1.u32 = sp - 416;  // the original's frame, with the box's corners where it put them
    mem.WriteV4Aligned(ctx.r1.u32 + 128, lo);
    mem.WriteV4Aligned(ctx.r1.u32 + 160, hi);
    ctx.r3.u64 = mem.Read<uint32_t>(scene + kSceneRenderer);
    ctx.r4.u64 = ctx.r1.u32 + 128;
    ctx.r5.u64 = ctx.r1.u32 + 160;
    Visibility_TestOcclusionBox(ctx, base);
    ctx.r1.u32 = sp;
    return ctx.r3.u32 != 0;
  };
  auto unoccluded = [&]() -> uint32_t {
    if (!mem.Read<uint32_t>(scene + kSceneOcclusion) || !occlusion_on) return 1;
    const V4 centre = mem.ReadV4Aligned(centre_va);
    const uint32_t cube = query(centre - Splat(radius), centre + Splat(radius));
    // The part's box lies inside the cube, so it can only hide more.
    if (!cube || !box) return cube;
    return query(box->lo, box->hi);
  };

  for (uint32_t view = 0; view < 4; ++view) {
    const int32_t mode = mem.Read<int32_t>(modes + 4 * view);
    uint32_t out = 0;
    if (mode != 0) {
      bool inside = true;
      if (mode != 2) {  // mode 2 skips the planes
        const uint32_t planes = scene + kSceneViews + view * kViewBytes;
        const V4 point = PlanePoint(mem, mask, mem.ReadV4Aligned(centre_va));
        inside = SphereInside(mem, point, radius, [&](uint32_t k) { return mem.ReadV4Aligned(planes + 16 * k); });
        inside = inside && (!box || BoxInside(mem, planes, box->lo, box->hi, point.e[3]));
      }
      if (inside && view != 2) {
        out = 1;  // only view 2 culls small and hidden entries
      } else if (inside) {
        // Entries with this flag are never culled for being small.
        const uint32_t queued = mem.Read<uint32_t>(entry);
        const bool keep = ((mem.Read<uint32_t>(queued + 84) | mem.Read<uint32_t>(queued + 88)) & 0x400000) != 0;
        bool small = false;
        if (!keep && small_cull_on) {
          const V4 d = mem.ReadV4Aligned(scene + kSceneCamera) - mem.ReadV4Aligned(centre_va);
          float size = static_cast<float>(double(radius) / double(Dot3(d, d)));
          size = static_cast<float>(double(size) * double(radius));
          size = static_cast<float>(double(size) * double(screen_factor));
          small = size < small_cull_limit;
        }
        out = small ? 0 : unoccluded();
      }
    }
    mem.Write<uint32_t>(entry + 4 + 4 * view, out);
  }
}

}  // namespace

void TestQueueEntry(PPCContext& ctx, uint8_t* base) { TestEntry(ctx, base, nullptr); }

void QueuePart(PPCContext& ctx, uint8_t* base) {
  const GuestMem mem{base};
  const uint32_t builder = ctx.r3.u32, scene = ctx.r4.u32, owner = ctx.r5.u32, holder = ctx.r6.u32;
  const uint32_t index = ctx.r7.u32, list = ctx.r8.u32;

  const uint32_t part = mem.Read<uint32_t>(mem.Read<uint32_t>(holder + 12) + 4) + index * 64;
  const V4 box_min = mem.ReadV4Aligned(part), box_max = mem.ReadV4Aligned(part + 16);
  const uint32_t lod = mem.Read<uint32_t>(part + 56);
  const V4 centre = (box_min + box_max) * mem.Read<float>(kHalf);
  const V4 extent = box_max - box_min;

  const uint32_t sp = ctx.r1.u32;
  ctx.r1.u32 = sp - 272;  // the original's frame: the centre at +96, the extent at +112
  mem.WriteV4Aligned(ctx.r1.u32 + 96, centre);
  mem.WriteV4Aligned(ctx.r1.u32 + 112, extent);
  ctx.r3.u64 = scene;
  ctx.r4.u64 = ctx.r1.u32 + 112;
  ctx.r5.u64 = ctx.r1.u32 + 96;
  Visibility_FindGridCell(ctx, base);
  const uint32_t cell = ctx.r3.u32;
  ctx.r1.u32 = sp;

  const uint32_t record = VisibilityRecord(mem, scene, cell);
  if (!mem.Read<uint32_t>(record) && !mem.Read<uint32_t>(record + 4) && !mem.Read<uint32_t>(record + 8) &&
      !mem.Read<uint32_t>(record + 12)) {
    return;
  }

  const uint32_t q = AllocQueueNode(mem, mem.Read<uint32_t>(builder));
  mem.Write<uint32_t>(q, owner);
  const uint32_t block = mem.Read<uint32_t>(q + 4);
  for (uint32_t off = 0; off < 64; off += 16) {
    mem.WriteV4Aligned(block + off, mem.ReadV4Aligned(kIdentity + off));
  }
  // Half the diagonal. The guest's root is its reciprocal estimate, which recompiles to 1 / sqrt.
  const float square = Dot3(extent, extent);
  const float diagonal = square == 0.0f ? square : square * (1.0f / std::sqrt(square));
  mem.Write<float>(q + 32, diagonal * mem.Read<float>(kHalf));
  mem.WriteV4Aligned(q + 16, centre);
  for (uint32_t off = 0; off < 16; off += 4) mem.Write<uint32_t>(q + 48 + off, mem.Read<uint32_t>(kNodeTail + off));
  mem.Write<uint32_t>(q + 84, mem.Read<uint32_t>(q + 84) | 0x14000);
  mem.Write<uint32_t>(q + 88, mem.Read<uint32_t>(q + 88) | 0x14000);
  mem.Write<uint32_t>(q + 80, lod);

  const uint32_t entry = Enqueue(mem, builder, list, q);
  ctx.r3.u64 = builder;
  ctx.r4.u64 = scene;
  ctx.r5.u64 = entry;
  ctx.r6.u64 = cell;
  ctx.r7.u64 = record;
  ctx.r8.u64 = q + 16;
  ctx.f1.f64 = mem.Read<float>(q + 32);
  const Box box{box_min, box_max};
  TestEntry(ctx, base, &box);
}

void UpdateObjectViews(PPCContext& ctx, uint8_t* base) {
  const GuestMem mem{base};
  const uint32_t object = ctx.r3.u32;
  const uint32_t sp = ctx.r1.u32;
  ctx.r1.u32 = sp - 160;  // the original's frame: the sphere's radius at +80, its centre at +96
  const uint32_t radius_va = ctx.r1.u32 + 80, centre_va = ctx.r1.u32 + 96;
  ctx.r4.u64 = centre_va;
  ctx.r5.u64 = radius_va;
  Visibility_GetObjectSphere(ctx, base);

  const float radius = mem.Read<float>(radius_va);
  uint32_t mask[4];
  LaneMask(ctx, mask);
  const V4 point = PlanePoint(mem, mask, mem.ReadV4Aligned(centre_va));
  uint32_t seen = 0;
  for (uint32_t view = 0; view < 2; ++view) {
    if (!mem.Read<uint32_t>(kObjectViews + 16 + 4 * view)) continue;
    const uint32_t planes = kObjectViews + 24 + view * 168 + 72;
    const bool inside = SphereInside(mem, point, radius, [&](uint32_t k) {
      V4 plane = mem.ReadV4(planes + 16 * k);
      plane.e[3] = -plane.e[3];
      return plane;
    });
    if (inside) seen |= 1u << view;
  }
  mem.Write<uint32_t>(object + 480, seen);
  ctx.r1.u32 = sp;

  // The object's pending time (+524), if any, less what has passed since its own clock (+520) last read.
  const float pending = mem.Read<float>(object + 524);
  const float zero = mem.Read<float>(kZFloor);
  if (pending == zero) return;
  const float now = mem.Read<float>(mem.Read<uint32_t>(object + 76) + 2868);
  const float passed = now - mem.Read<float>(object + 520);
  mem.Write<float>(object + 520, now);
  const float left = pending - passed;
  mem.Write<float>(object + 524, -left >= 0.0f ? zero : left);
}

}  // namespace renut::visibility

// BOOL Visibility_TestOcclusionBox(renderer, const float4* box_min, const float4* box_max).
extern "C" void __imp__Visibility_TestOcclusionBox(PPCContext& __restrict, uint8_t*);
REX_HOOK_RAW(Visibility_TestOcclusionBox) {
  using namespace renut::visibility;
  const GuestMem mem{base};
  uint32_t visible = 0;
  if (!QueryBox(mem, ctx.r3.u32, mem.ReadV4Aligned(ctx.r4.u32), mem.ReadV4Aligned(ctx.r5.u32), visible)) {
    __imp__Visibility_TestOcclusionBox(ctx, base);
    return;
  }
  ctx.r3.u64 = visible;
}

// void Visibility_WalkGrid(builder, scene, node, list, row0 r7:r8, row1 r9:r10; stack: row2, row3, level).
extern "C" void __imp__Visibility_WalkGrid(PPCContext& __restrict, uint8_t*);
REX_HOOK_RAW(Visibility_WalkGrid) {
  using namespace renut::visibility;
  const GuestMem mem{base};
  if (!ProjectionReady(mem)) {
    __imp__Visibility_WalkGrid(ctx, base);
    return;
  }

  WalkArgs args{
      .builder = ctx.r3.u32,
      .scene = ctx.r4.u32,
      .list = ctx.r6.u32,
      .level = mem.Read<uint32_t>(ctx.r1.u32 + 116),
      .rows = {PairToV4(ctx.r7.u64, ctx.r8.u64), PairToV4(ctx.r9.u64, ctx.r10.u64),
               mem.ReadV4Aligned(ctx.r1.u32 + 80), mem.ReadV4Aligned(ctx.r1.u32 + 96)},
  };
  LaneMask(ctx, args.select_mask);
  for (int i = 0; i < 4; ++i) args.cell_floor.e[i] = ctx.v77.f32[3 - i];

  GridWalker(mem, args).Walk(ctx.r5.u32);
}
