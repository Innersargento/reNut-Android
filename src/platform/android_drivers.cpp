#include "platform/android_drivers.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <string>

#include <rex/driver_context.h>
#include <rex/driver_module.h>
#include <rex/driver_registration.h>
#include <rex/hid/input_driver.h>
#include <rex/module.h>
#include <rex/ui/ui_driver.h>

#include "platform/log.h"
#include "platform/touch_input.h"

namespace renut::android {
namespace {

// ---------------------------------------------------------------------------
// The window
// ---------------------------------------------------------------------------

std::mutex g_surface_mutex;
ANativeWindow* g_surface = nullptr;

class WindowEvents {
 public:
  enum class Kind { kResize, kFocus, kClose };
  struct Event {
    Kind kind;
    bool focused;
  };

  void Post(Kind kind, bool focused = false) {
    {
      std::lock_guard lock(mutex_);
      events_.push_back({kind, focused});
    }
    condition_.notify_all();
  }
  void Wake() {
    {
      std::lock_guard lock(mutex_);
      woken_ = true;
    }
    condition_.notify_all();
  }
  // Waits for an event or a wake-up, and returns what is queued.
  std::deque<Event> Wait(uint32_t timeout_ms) {
    std::unique_lock lock(mutex_);
    if (events_.empty() && !woken_ && timeout_ms) {
      condition_.wait_for(lock, std::chrono::milliseconds(timeout_ms), [this] { return !events_.empty() || woken_; });
    }
    woken_ = false;
    std::deque<Event> taken;
    taken.swap(events_);
    return taken;
  }

 private:
  std::mutex mutex_;
  std::condition_variable condition_;
  std::deque<Event> events_;
  bool woken_ = false;
};

WindowEvents g_events;

class WindowDriver final : public rex::ui::IUIDriver {
 public:
  std::string_view GetName() const override { return "android"; }
  rex::Result<void> Initialize(rex::IDriverContext&) override { return rex::Ok(); }
  void Shutdown() override { opened_ = false; }

  bool HasDisplay() const override { return Surface() != nullptr; }

  // The window is the Java surface, already there: opening it is reading its size.
  rex::Result<void> OpenWindow(const rex::ui::WindowConfig&) override {
    if (!Surface()) return rex::Err(rex::ErrorCategory::kPlatform, "there is no surface to draw in");
    opened_ = true;
    return rex::Ok();
  }
  void CloseUIWindow() override { opened_ = false; }

  void SetTitle(std::string_view) override {}
  void SetSize(rex::u32, rex::u32) override {}
  void SetLimits(rex::u32, rex::u32, rex::ui::AspectRatio) override {}
  void SetFullscreen(bool, bool, rex::i32, rex::u32, rex::u32) override {}
  void RaiseWindow() override {}
  void SetCursorShape(bool, rex::ui::CursorShape) override {}
  void SetPointerMode(rex::PointerMode) override {}
  void CaptureMouse(bool) override {}
  rex::f32 GetContentScale() const override { return 1.0f; }

  rex::ui::WindowSize GetWindowSize() const override {
    std::lock_guard lock(g_surface_mutex);
    if (!g_surface) return {};
    const int width = ANativeWindow_getWidth(g_surface), height = ANativeWindow_getHeight(g_surface);
    return {width > 0 ? uint32_t(width) : 0u, height > 0 ? uint32_t(height) : 0u};
  }
  bool HasFocus() const override { return focused_.load(); }
  void SetTextInputActive(bool) override {}

  // Plume is handed the surface by the app (PlumeRenderer::Start), not through the SDK's native window
  // description, which has no Android window.
  rex::Result<rex::NativeWindow> GetNativeWindow() const override {
    return rex::Err<rex::NativeWindow>(rex::ErrorCategory::kNotFound, "the window is an Android surface");
  }

  bool WaitEvents(rex::ui::IUIEventListener& listener, rex::u32 timeout_ms) override {
    for (const auto& event : g_events.Wait(timeout_ms)) {
      switch (event.kind) {
        case WindowEvents::Kind::kResize: {
          rex::ui::UISetupEvent resized(rex::ui::UIEvent::Type::kResize);
          listener.OnUIEvent(resized);
          break;
        }
        case WindowEvents::Kind::kFocus: {
          focused_.store(event.focused);
          rex::ui::UISetupEvent focus(rex::ui::UIEvent::Type::kFocus);
          listener.OnUIEvent(focus);
          break;
        }
        case WindowEvents::Kind::kClose: {
          rex::ui::UIEvent close(rex::ui::UIEvent::Type::kClose);
          listener.OnUIEvent(close);
          quit_ = true;
          break;
        }
      }
    }
    return !quit_;
  }
  void WakeUp() override { g_events.Wake(); }

  rex::Result<rex::u32> ShowMessageBox(rex::MessageType, std::string_view title, std::string_view body,
                                       std::span<const std::string>) override {
    REXLOG_CAT_WARN(rex::log::renut, "{}: {}", title, body);
    return rex::Err<rex::u32>(rex::ErrorCategory::kPlatform, "the app shows no message boxes");
  }
  rex::Result<std::vector<std::filesystem::path>> ShowFileDialog(const rex::ui::FileDialogConfig&) override {
    return rex::Err<std::vector<std::filesystem::path>>(rex::ErrorCategory::kPlatform, "the app has no file dialog");
  }
  std::vector<rex::ui::Monitor> GetDisplays() override {
    const rex::ui::WindowSize size = GetWindowSize();
    rex::ui::Monitor monitor;
    monitor.name = "Android";
    monitor.width = size.width_px;
    monitor.height = size.height_px;
    // The surface is the whole area a window can cover.
    monitor.usable_width = size.width_px;
    monitor.usable_height = size.height_px;
    return {monitor};
  }
  std::vector<rex::platform::HostLocale> GetPreferredLocales() override { return {{"en", "US"}}; }
  std::string GetClipboardText() override { return {}; }
  void SetClipboardText(std::string_view) override {}

 private:
  bool opened_ = false;
  bool quit_ = false;
  std::atomic<bool> focused_{true};
};

// ---------------------------------------------------------------------------
// The module
// ---------------------------------------------------------------------------

std::unique_ptr<rex::IDriver> CreateWindow() { return std::make_unique<WindowDriver>(); }
std::unique_ptr<rex::IDriver> CreateInput() { return std::make_unique<TouchInput>(); }

// No graphics driver: the app runs without one (GraphicsFamily::kNone) and hosts its GPU backend itself
// (gpu/core/host.cpp).
// No audio driver either: the app writes the game's sound itself (audio_output.h).
const std::array<rex::DriverRegistration, 2> kDrivers = {
    rex::DriverRegistration{rex::DriverType::kUI, "android", {}, &CreateWindow},
    rex::DriverRegistration{rex::DriverType::kInput, "touch", {}, &CreateInput},
};

class Drivers final : public rex::Module, public rex::IDriverModule {
 public:
  REX_MODULE_NAME("renut-drivers")
  REX_SERVES(rex::IDriverModule)

  std::span<const rex::DriverRegistration> GetDrivers() const override { return kDrivers; }
};

}  // namespace

rex::IModule* DriverModule() {
  static Drivers module;
  return &module;
}

void SetSurface(ANativeWindow* window) {
  std::lock_guard lock(g_surface_mutex);
  if (window) ANativeWindow_acquire(window);
  if (g_surface) ANativeWindow_release(g_surface);
  g_surface = window;
}

ANativeWindow* Surface() {
  std::lock_guard lock(g_surface_mutex);
  return g_surface;
}

void NotifyResized() { g_events.Post(WindowEvents::Kind::kResize); }
void NotifyFocus(bool focused) { g_events.Post(WindowEvents::Kind::kFocus, focused); }
void NotifyClose() { g_events.Post(WindowEvents::Kind::kClose); }

}  // namespace renut::android
