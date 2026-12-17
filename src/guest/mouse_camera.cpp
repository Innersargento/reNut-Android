// The mouse camera. Ported from reNut's for the PC (src/renut_engine/game/mouse_camera.cpp of
// masterspike52/reNut), whose addresses are those of the US game with Title Update 3; this build is
// the European base game (byte for byte the US base), so each one was found again by matching the
// two executables' functions:
//   camera update      sub_822C0448 -> sub_822F0B20
//   yaw input          sub_821B42B8 -> sub_821E4368
//   pitch input        sub_821B4050 -> sub_821E4100
//   stick snap turn    sub_821B4128 -> sub_821E41D8
//   player profiles    0x82E1B280   -> 0x82FAD9F0
//   frame delta (s)    0x82E19924   -> 0x82FAC644
// The input device (inputDeviceCreatePlayerPad, sub_823A09E8 here) has the same layout in both: its
// type at +8 (3: a player's pad), its player's profile at +368.
//
// The PC version follows player one; here the mouse plays as whichever player the keyboard and mouse
// were given in the controller menu.

#include "guest/mouse_camera.h"

#include <atomic>
#include <bit>
#include <cstdint>
#include <cstring>
#include <mutex>

#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#include "guest/guest_address.h"

namespace {

// Guest data.
constexpr uint32_t kPlayerProfiles = 0x82FAD9F0;     // the local players' profiles, by player
constexpr uint32_t kFrameDeltaSeconds = 0x82FAC644;  // the frame's time step, float seconds
constexpr uint32_t kDeviceType = 8;
constexpr uint32_t kDevicePlayerPad = 3;
constexpr uint32_t kDeviceProfile = 368;

// Turn input per count of mouse motion per second of frame, as on the PC (its sensitivity 1).
constexpr double kMouseScale = 0.0015;

uint32_t Load32(uint8_t* base, uint32_t va) {
  uint32_t value;
  std::memcpy(&value, renut::GuestPtr(base, va), sizeof(value));
  return __builtin_bswap32(value);
}

float LoadFloat(uint8_t* base, uint32_t va) { return std::bit_cast<float>(Load32(base, va)); }

// Motion since a camera last took it: the UI thread adds, the game thread takes.
std::mutex g_motion_mutex;
float g_motion_x = 0.0f, g_motion_y = 0.0f;
// The player the captured mouse plays as, -1 while it is not captured.
std::atomic<int> g_player{-1};

// The motion player `player`'s camera takes this frame, set for the camera update's duration.
struct Frame {
  bool active = false;
  float x = 0.0f, y = 0.0f;
};
thread_local Frame t_frame;
thread_local bool t_in_snap_check = false;

bool IsPlayersPad(uint8_t* base, uint32_t device, int player) {
  if (!device || player < 0 || player > 1) return false;
  const uint32_t profile = Load32(base, kPlayerProfiles + 4 * uint32_t(player));
  return profile && Load32(base, device + kDeviceType) == kDevicePlayerPad &&
         Load32(base, device + kDeviceProfile) == profile;
}

// Turn input for this frame's motion along one axis (0 without motion).
double MouseInput(uint8_t* base, float motion) {
  const float dt = LoadFloat(base, kFrameDeltaSeconds);
  if (motion == 0.0f || !(dt > 0.0f)) return 0.0;
  return double(motion) * kMouseScale / dt;
}

}  // namespace

namespace renut::mouse_camera {

void SetCaptured(int player) {
  std::lock_guard lock(g_motion_mutex);
  g_motion_x = g_motion_y = 0.0f;
  g_player.store(player == 0 || player == 1 ? player : -1, std::memory_order_release);
}

void AddMotion(float dx, float dy) {
  if (g_player.load(std::memory_order_acquire) < 0) return;
  std::lock_guard lock(g_motion_mutex);
  g_motion_x += dx;
  g_motion_y += dy;
}

}  // namespace renut::mouse_camera

// void sub_822F0B20(camera, input device, double dt, ..., mode, ...) (PC sub_822C0448).
extern "C" void __imp__sub_822F0B20(PPCContext& __restrict, uint8_t*);
REX_HOOK_RAW(sub_822F0B20) {
  Frame frame;
  const int player = g_player.load(std::memory_order_acquire);
  if (player >= 0 && IsPlayersPad(base, ctx.r4.u32, player)) {
    std::lock_guard lock(g_motion_mutex);
    frame = {true, g_motion_x, g_motion_y};
    g_motion_x = g_motion_y = 0.0f;
  }
  t_frame = frame;
  __imp__sub_822F0B20(ctx, base);
  t_frame = {};
}

// double sub_821E4368(device): yaw input; -1 turns the camera right as the stick pushed right does
// (PC sub_821B42B8).
extern "C" void __imp__sub_821E4368(PPCContext& __restrict, uint8_t*);
REX_HOOK_RAW(sub_821E4368) {
  if (!t_frame.active || t_in_snap_check || t_frame.x == 0.0f) {
    __imp__sub_821E4368(ctx, base);
    return;
  }
  ctx.f1.f64 = -MouseInput(base, t_frame.x);
}

// double sub_821E4100(device): pitch input; +1 as the stick pushed up (PC sub_821B4050).
extern "C" void __imp__sub_821E4100(PPCContext& __restrict, uint8_t*);
REX_HOOK_RAW(sub_821E4100) {
  if (!t_frame.active || t_frame.y == 0.0f) {
    __imp__sub_821E4100(ctx, base);
    return;
  }
  ctx.f1.f64 = -MouseInput(base, t_frame.y);
}

// int sub_821E41D8(double dt, camera, state, device): the stick snap turn; it reads the stick only
// (PC sub_821B4128).
extern "C" void __imp__sub_821E41D8(PPCContext& __restrict, uint8_t*);
REX_HOOK_RAW(sub_821E41D8) {
  t_in_snap_check = true;
  __imp__sub_821E41D8(ctx, base);
  t_in_snap_check = false;
}
