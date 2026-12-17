#pragma once
// The mouse turns the camera of the player the keyboard and mouse play as, as in reNut for the PC
// (src/renut_engine/game/mouse_camera.cpp of masterspike52/reNut): directly, in every camera mode,
// with no deadzone nor stick response curve. The app captures the mouse (a click on the game) and
// passes on its motion; the camera hooks are in mouse_camera.cpp.

namespace renut::mouse_camera {

// UI thread: the mouse is captured for `player` (0 or 1), or no longer (-1). Drops motion not yet taken.
void SetCaptured(int player);

// UI thread: motion of the captured mouse, in its own counts (pixels).
void AddMotion(float dx, float dy);

}  // namespace renut::mouse_camera
