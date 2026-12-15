// The app's drivers for the SDK's systems on Android, served by one module the app registers in code
// (RenutApp::OnRegisterModules): the window (ui "android") and the controllers (hid "touch", touch_input.h).
// There is no graphics driver and no audio driver: the app hosts its GPU backend (gpu/core/host.cpp) and writes
// the game's sound (audio_output.h) itself.
#pragma once
#include <android/native_window.h>

#include <cstdint>

namespace rex {
class IModule;
}

namespace renut::android {

// The module that serves the drivers.
rex::IModule* DriverModule();

// The window the game draws in, from the Java surface. The driver holds a reference of its own.
// Null while there is none (the app is in the background).
void SetSurface(ANativeWindow* window);
ANativeWindow* Surface();

// The window's life, as the activity reports it: the size changed, the window gained or lost focus, or the
// player closed it. Any thread; the UI thread hears of it the next time it waits for events.
void NotifyResized();
void NotifyFocus(bool focused);
void NotifyClose();

}  // namespace renut::android
