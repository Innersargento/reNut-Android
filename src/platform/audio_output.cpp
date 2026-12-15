// The game's sound, from its render callback to the device (see audio_output.h).
#include "platform/audio_output.h"

#include <aaudio/AAudio.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <stop_token>
#include <string>
#include <thread>

#include <rex/kernel/types/status.h>
#include <rex/utility.h>

#include "guest/host_support.h"
#include "platform/audio_threads.h"
#include "platform/guest.h"
#include "platform/log.h"

namespace renut::audio_output {
namespace {

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;

// The console's frame: 256 samples of six channels at 48 kHz (5.33 ms), folded here to stereo.
constexpr int32_t kSampleRate = 48000;
constexpr int32_t kFrameSamples = 256;
constexpr int32_t kGuestChannels = 6;
constexpr int32_t kChannels = 2;
constexpr auto kPeriod = std::chrono::nanoseconds(1'000'000'000LL * kFrameSamples / kSampleRate);
using StereoFrame = std::array<float, kFrameSamples * kChannels>;

// The handle of the title's one render client (the console's are 0x4155xxxx; Banjo registers one).
constexpr uint32_t kDriverHandle = 0x41550000;

// The device's buffer, in frames of the device (a sample of each channel). It starts at three periods (16 ms). An
// underrun the game's mixer causes grows it at once to hold the callback that caused it and a period more (at
// least a period more than it was), so a load's slow callbacks cost one underrun, not one for each period they
// lack. After 30 s without one it shrinks a period every 5 s, down to what holds the slowest callback since. Never
// past 85 ms, the queue of the SDK's audio system that this replaces; the stream is opened with room for it, as
// AAudio's default capacity (16 bursts, 32 ms on a phone) is shorter than a slow callback in a load.
constexpr int32_t kLeastFrames = 3 * kFrameSamples;
constexpr int32_t kMostFrames = 16 * kFrameSamples;
constexpr auto kShrinkAfter = 30s;
constexpr auto kShrinkEvery = 5s;
// A callback this long is the game stalled (a load, the player's pause reached inside it), not jitter that a
// larger buffer would absorb: the underruns behind it do not grow the buffer.
constexpr auto kStall = 100ms;
// The longest a write waits for the device: past it, the device stopped taking frames.
constexpr int64_t kWriteTimeoutNs = 200'000'000;
constexpr auto kReopenEvery = 1s;
constexpr auto kReportEvery = 10s;
// Unregistering and quiescing wait this long for a running callback, as the old audio output did.
constexpr auto kUnregisterWait = 1s;
// The output thread, asked to stop, may be inside the callback waiting for a mixer thread already stopped.
constexpr auto kStopGrace = 500ms;

// True on the output thread while it runs the title's render callback.
thread_local bool t_in_callback = false;

// A frame faded out over its length: what follows the last frame the title submitted, so its sound does not stop
// on a click (a client unregistered or quiesced, a frame the title did not submit in time).
StereoFrame FadedOut(StereoFrame frame) {
  for (int32_t n = 0; n < kFrameSamples; ++n) {
    const float level = float(kFrameSamples - 1 - n) / float(kFrameSamples);
    frame[2 * n] *= level;
    frame[2 * n + 1] *= level;
  }
  return frame;
}

uint32_t LoadGuest32(uint32_t address) {
  uint32_t value;
  std::memcpy(&value, host::Virtual(address), sizeof value);
  return __builtin_bswap32(value);
}

void StoreGuest32(uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(host::Virtual(address), &value, sizeof value);
}

// Folds a guest frame (front left, front right, center, LFE, back left, back right, 256 big-endian floats each)
// to interleaved stereo with the SDK mixer's weights (ITU-R BS.775 without the LFE). False, with silence, for a
// frame with a sample that is not finite.
bool Fold(uint32_t samples, StereoFrame& out) {
  std::array<float, kGuestChannels * kFrameSamples> planar;
  const uint8_t* guest = host::Virtual(samples);
  for (size_t i = 0; i < planar.size(); ++i) {
    uint32_t raw;
    std::memcpy(&raw, guest + 4 * i, sizeof raw);
    planar[i] = std::bit_cast<float>(__builtin_bswap32(raw));
    if (!std::isfinite(planar[i])) {
      out.fill(0.0f);
      return false;
    }
  }
  constexpr float kCenter = 0.70710678f, kSurround = 0.70710678f, kScale = 0.58578644f;
  const float* fl = planar.data();
  const float* fr = fl + kFrameSamples;
  const float* fc = fl + 2 * kFrameSamples;
  const float* bl = fl + 4 * kFrameSamples;
  const float* br = fl + 5 * kFrameSamples;
  for (int32_t n = 0; n < kFrameSamples; ++n) {
    const float mid = fc[n] * kCenter;
    out[2 * n] = std::clamp((fl[n] + mid + bl[n] * kSurround) * kScale, -1.0f, 1.0f);
    out[2 * n + 1] = std::clamp((fr[n] + mid + br[n] * kSurround) * kScale, -1.0f, 1.0f);
  }
  return true;
}

// What the log reports every ten seconds, when something went wrong in them.
struct Report {
  Clock::time_point window = Clock::now();
  int64_t xruns = 0, xruns_after_stall = 0, missing = 0;
  Clock::duration slowest{};

  void Log(int32_t buffer_frames) {
    const auto now = Clock::now();
    if (now - window < kReportEvery) return;
    if (xruns || missing) {
      REXLOG_CAT_WARN(rex::log::renut,
                      "Renut: audio: the device ran out {} times in the last {} s ({} after a stall of the game), "
                      "{} frames not submitted; slowest callback {:.1f} ms; buffer {} frames ({:.1f} ms)",
                      xruns, std::chrono::duration_cast<std::chrono::seconds>(now - window).count(),
                      xruns_after_stall, missing, std::chrono::duration<double, std::milli>(slowest).count(),
                      buffer_frames, buffer_frames * 1000.0 / kSampleRate);
    }
    *this = Report{};
  }
};

// The AAudio stream: low latency, stereo floats at 48 kHz, written with blocking writes (no data callback).
// Used by the output thread only.
class Device {
 public:
  Device() = default;
  Device(const Device&) = delete;
  Device& operator=(const Device&) = delete;
  ~Device() { Close(nullptr); }

  bool IsOpen() const { return stream_ != nullptr; }
  int32_t BufferFrames() const { return buffer_; }

  bool Open() {
    AAudioStreamBuilder* builder = nullptr;
    if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK || !builder) return Failed("AAudio_createStreamBuilder failed");
    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setChannelCount(builder, kChannels);
    AAudioStreamBuilder_setSampleRate(builder, kSampleRate);
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_GAME);
    AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_MUSIC);
    AAudioStreamBuilder_setBufferCapacityInFrames(builder, kMostFrames);
    // A session id keeps the stream off MMAP (AAudio gives MMAP no sessions or effects) and on AudioFlinger's fast
    // mixer, still low latency. On MMAP the stream's frames go straight to the DMA of the audio chip, and on the
    // Exynos of the Galaxy S2x the chip itself ran out (A-Box "DMA UNDERRUN" in logcat) all through play, every few
    // seconds, with the stream's own buffer full: crackling no buffer of ours can remove.
    AAudioStreamBuilder_setSessionId(builder, AAUDIO_SESSION_ID_ALLOCATE);
    AAudioStreamBuilder_setErrorCallback(builder, &Device::OnError, this);
    const aaudio_result_t opened = AAudioStreamBuilder_openStream(builder, &stream_);
    AAudioStreamBuilder_delete(builder);
    if (opened != AAUDIO_OK || !stream_) {
      stream_ = nullptr;
      return Failed(std::string("AAudio openStream failed: ") + AAudio_convertResultToText(opened));
    }
    // AAudio converts the rate it was asked for; a stream at another one would play at the wrong pitch.
    if (const int32_t rate = AAudioStream_getSampleRate(stream_); rate != kSampleRate) {
      Close(nullptr);
      return Failed("the stream opened at " + std::to_string(rate) + " Hz");
    }

    burst_ = std::max<int32_t>(AAudioStream_getFramesPerBurst(stream_), 1);
    const int32_t capacity = AAudioStream_getBufferCapacityInFrames(stream_);
    least_ = std::min(capacity, std::max(Bursts(kLeastFrames), 2 * burst_));
    most_ = std::max(least_, std::min(capacity, Bursts(kMostFrames)));
    step_ = Bursts(kFrameSamples);
    SetBuffer(least_);
    floor_ = least_;

    // Silence for the whole buffer before the start, so the device does not run out at its first read.
    static constexpr StereoFrame kSilence{};
    for (int32_t primed = 0; primed < buffer_;) {
      const aaudio_result_t written =
          AAudioStream_write(stream_, kSilence.data(), std::min(kFrameSamples, buffer_ - primed), 0);
      if (written <= 0) break;
      primed += written;
    }
    if (const aaudio_result_t started = AAudioStream_requestStart(stream_); started != AAUDIO_OK) {
      Close(nullptr);
      return Failed(std::string("AAudio requestStart failed: ") + AAudio_convertResultToText(started));
    }
    lost_.store(false, std::memory_order_relaxed);
    xruns_ = AAudioStream_getXRunCount(stream_);
    calm_since_ = shrunk_at_ = Clock::now();
    failing_ = false;
    REXLOG_CAT_INFO(rex::log::renut,
                    "Renut: audio output: {} Hz, burst {} frames, buffer {} frames ({:.1f} ms; {} to {} of {}), "
                    "performance mode {}, sharing mode {}",
                    AAudioStream_getSampleRate(stream_), burst_, buffer_, Millis(buffer_), least_, most_, capacity,
                    int(AAudioStream_getPerformanceMode(stream_)), int(AAudioStream_getSharingMode(stream_)));
    return true;
  }

  void Close(const char* why) {
    AAudioStream* stream = std::exchange(stream_, nullptr);
    if (!stream) return;
    AAudioStream_requestStop(stream);
    AAudioStream_close(stream);
    if (why) REXLOG_CAT_INFO(rex::log::renut, "Renut: audio output: device closed ({})", why);
  }

  // Writes a period, waiting for the device to have room for it: what paces the output thread. Then follows the
  // device's underruns: one after a callback shorter than a stall grows the buffer to hold that callback; a
  // stall's do not. `took` is how long the callback of this period ran.
  void Write(const StereoFrame& frame, Clock::duration took, Report& report) {
    const bool after_stall = took >= kStall;
    if (lost_.load(std::memory_order_relaxed)) {
      Close("the device was lost");
      return;
    }
    for (int32_t done = 0; done < kFrameSamples;) {
      const aaudio_result_t written =
          AAudioStream_write(stream_, frame.data() + done * kChannels, kFrameSamples - done, kWriteTimeoutNs);
      if (written <= 0) {
        REXLOG_CAT_WARN(rex::log::renut, "Renut: audio output: the device took no frames ({})",
                        written < 0 ? AAudio_convertResultToText(written) : "timed out");
        Close("it stopped taking frames");
        return;
      }
      done += written;
    }

    const auto now = Clock::now();
    // Shrinking stops at what holds the slowest callback since the last underrun: under it, the next one like it
    // runs the device out again (play's callbacks reach 18 ms on a phone, past the 16 ms of the start).
    if (!after_stall) floor_ = std::min(std::max(floor_, Holding(took)), most_);
    const int32_t xruns = AAudioStream_getXRunCount(stream_);
    if (xruns > xruns_) {
      report.xruns += xruns - xruns_;
      if (after_stall) report.xruns_after_stall += xruns - xruns_;
      xruns_ = xruns;
      calm_since_ = now;
      floor_ = least_;
      if (!after_stall && buffer_ < most_) SetBuffer(std::min(std::max(buffer_ + step_, Holding(took)), most_));
    } else if (buffer_ > floor_ && now - calm_since_ >= kShrinkAfter && now - shrunk_at_ >= kShrinkEvery) {
      SetBuffer(std::max(buffer_ - step_, floor_));
      shrunk_at_ = now;
      REXLOG_CAT_INFO(rex::log::renut, "Renut: audio output: no underrun in {} s, buffer down to {} frames ({:.1f} ms)",
                      std::chrono::duration_cast<std::chrono::seconds>(now - calm_since_).count(), buffer_,
                      Millis(buffer_));
    }
  }

  // At the end: the device plays out what it holds, then closes.
  void DrainAndClose() {
    if (!stream_) return;
    if (AAudioStream_requestStop(stream_) == AAUDIO_OK) {
      aaudio_stream_state_t state = AAUDIO_STREAM_STATE_UNINITIALIZED;
      AAudioStream_waitForStateChange(stream_, AAUDIO_STREAM_STATE_STOPPING, &state, 2 * kWriteTimeoutNs);
    }
    Close(nullptr);
  }

 private:
  // The device went away (headphones, a route change). AAudio reports it from a thread of its own: the output
  // thread closes the stream at its next write and opens a new one.
  static void OnError(AAudioStream*, void* user, aaudio_result_t error) {
    REXLOG_CAT_WARN(rex::log::renut, "Renut: audio output: stream error {}", AAudio_convertResultToText(error));
    static_cast<Device*>(user)->lost_.store(true, std::memory_order_relaxed);
  }

  // Logged once until the device opens again: the thread tries every second.
  bool Failed(const std::string& why) {
    if (!failing_) REXLOG_CAT_WARN(rex::log::renut, "Renut: audio output: the device did not open: {}", why);
    failing_ = true;
    return false;
  }

  void SetBuffer(int32_t frames) {
    const int32_t granted = AAudioStream_setBufferSizeInFrames(stream_, frames);
    buffer_ = granted > 0 ? granted : AAudioStream_getBufferSizeInFrames(stream_);
  }

  // The buffer that holds a callback this long and the period it then writes.
  int32_t Holding(Clock::duration took) const {
    const int64_t frames = std::chrono::duration_cast<std::chrono::microseconds>(took).count() * kSampleRate / 1'000'000;
    return Bursts(int32_t(frames) + kFrameSamples);
  }

  int32_t Bursts(int32_t frames) const { return (frames + burst_ - 1) / burst_ * burst_; }
  static double Millis(int32_t frames) { return frames * 1000.0 / kSampleRate; }

  AAudioStream* stream_ = nullptr;
  std::atomic<bool> lost_{false};
  int32_t burst_ = 1, least_ = 0, most_ = 0, step_ = 0, buffer_ = 0, xruns_ = 0, floor_ = 0;
  Clock::time_point calm_since_{}, shrunk_at_{};
  bool failing_ = false;
};

class Output {
 public:
  uint32_t Register(uint32_t callback_ptr, uint32_t driver_ptr) {
    using namespace rex::kernel;
    if (!callback_ptr) return X_E_INVALIDARG;
    const uint32_t callback = LoadGuest32(callback_ptr);
    const uint32_t context = LoadGuest32(callback_ptr + 4);
    if (!callback) return X_E_INVALIDARG;
    {
      std::lock_guard lock(mutex_);
      if (callback_) {
        REXLOG_CAT_WARN(rex::log::renut, "Renut: audio output: a second render client is refused (callback {:08X})",
                        callback);
        return X_STATUS_NO_MEMORY;
      }
      // The callback gets the address of a word that holds its context, as the SDK hands it.
      if (!context_block_) context_block_ = host::SystemAlloc(4, 4);
      if (!context_block_) return X_STATUS_NO_MEMORY;
      StoreGuest32(context_block_, context);
      callback_ = callback;
    }
    if (!StartThread()) {
      std::lock_guard lock(mutex_);
      callback_ = 0;
      return X_STATUS_UNSUCCESSFUL;
    }
    if (driver_ptr) StoreGuest32(driver_ptr, kDriverHandle);
    REXLOG_CAT_INFO(rex::log::renut, "Renut: audio output: render client {:08X} ({:08X}) registered", callback, context);
    return X_ERROR_SUCCESS;
  }

  // On the console this does not return while the client's callback runs, and Banjo relies on it: its audio
  // engine's destructor (IDB 0x82666C80) unregisters the client, then sets the engine event 0x82FA7C3C once and
  // waits for its mixer leader thread (sub_82664508) to end. The callback (sub_82664B70) sets that same event to
  // ask the leader for a frame; one still running would take the destructor's wake-up for a frame request, the
  // leader would go back to waiting and the destructor would wait for it for ever (the first 3D scene, or the
  // next load, froze with the sound cut).
  void Unregister(uint32_t driver) {
    std::unique_lock lock(mutex_);
    if (driver != kDriverHandle || !callback_) return;
    callback_ = 0;
    WaitForCallback(lock, "its client was unregistered");
  }

  void Quiesce() {
    std::unique_lock lock(mutex_);
    quiet_ = true;
    WaitForCallback(lock, "the output was quiesced");
  }

  void Submit(uint32_t driver, uint32_t samples) {
    if (driver != kDriverHandle || !samples) return;
    StereoFrame frame;
    const bool finite = Fold(samples, frame);
    std::lock_guard lock(mutex_);
    if (!t_in_callback && !warned_outside_) {
      warned_outside_ = true;
      REXLOG_CAT_WARN(rex::log::renut, "Renut: audio output: a frame was submitted outside the render callback");
    }
    // A frame with a sample that is not finite is silence, and the next one ramps back in.
    if (!finite) {
      level_ = 0.0f;
    } else if (level_ < 1.0f) {
      const float step = (1.0f - level_) / float(kFrameSamples);
      for (int32_t n = 0; n < kFrameSamples; ++n) {
        level_ += step;
        frame[2 * n] *= level_;
        frame[2 * n + 1] *= level_;
      }
      level_ = 1.0f;
    }
    pending_ = frame;
    has_pending_ = true;
  }

  void Stop() {
    rex::ScopeGuard thread;
    {
      std::lock_guard lock(start_mutex_);
      thread = std::move(thread_);
      started_ = false;
    }
    thread.Reset();
    std::lock_guard lock(mutex_);
    callback_ = 0;
    quiet_ = false;
    has_pending_ = false;
    if (context_block_) {
      host::SystemFree(context_block_);
      context_block_ = 0;
    }
  }

 private:
  // Waits for the callback running to return; not from inside it, which cannot wait for itself. Bounded, in case
  // the caller holds something the callback is blocked on.
  void WaitForCallback(std::unique_lock<std::mutex>& lock, const char* after) {
    if (t_in_callback) return;
    if (!callback_done_.wait_for(lock, kUnregisterWait, [this] { return !in_callback_; })) {
      REXLOG_CAT_WARN(rex::log::renut, "Renut: audio output: the render callback was still running {} s after {}",
                      kUnregisterWait.count(), after);
    }
  }

  bool StartThread() {
    std::lock_guard lock(start_mutex_);
    if (started_) return true;
    auto started = host::StartHostThread("Audio Output", [this](std::stop_token stop) { Run(stop); }, kStopGrace);
    if (!started) {
      REXLOG_CAT_ERROR(rex::log::renut, "Renut: audio output: its thread did not start: {}", started.error().message);
      return false;
    }
    thread_ = std::move(*started);
    started_ = true;
    return true;
  }

  // The output thread: a period at a time, the callback, then the frame to the device, whose room paces the loop.
  // Without a device (none yet, or one lost) a timer of the period paces it, so the game is still asked for its
  // frames, and a new device is tried every second.
  void Run(std::stop_token stop) {
    audio::RaiseOutputThreads();
    Device device;
    Report report;
    StereoFrame frame{}, last{};
    bool fresh = false;  // the frame of the period before came from the title
    auto next_period = Clock::now();
    auto retry_at = Clock::time_point{};
    while (!stop.stop_requested()) {
      // The player's pause: the device is let go and the game is not asked for frames until it ends.
      if (renut::IsTitlePaused()) {
        device.Close("paused");
        while (renut::IsTitlePaused() && !stop.stop_requested()) std::this_thread::sleep_for(20ms);
        next_period = Clock::now();
        continue;
      }
      if (!device.IsOpen() && Clock::now() >= retry_at) {
        if (!device.Open()) retry_at = Clock::now() + kReopenEvery;
      }

      const auto called_at = Clock::now();
      const bool called = CallClient();
      const auto took = Clock::now() - called_at;
      report.slowest = std::max(report.slowest, took);
      if (TakeFrame(frame)) {
        last = frame;
        fresh = true;
      } else {
        if (called) ++report.missing;
        if (fresh) frame = FadedOut(last);
        fresh = false;
      }

      if (device.IsOpen()) {
        device.Write(frame, took, report);
      } else {
        next_period += kPeriod;
        const auto now = Clock::now();
        if (next_period < now) next_period = now;
        std::this_thread::sleep_until(next_period);
      }
      report.Log(device.BufferFrames());
    }
    if (fresh && device.IsOpen()) device.Write(FadedOut(last), Clock::duration::zero(), report);
    device.DrainAndClose();
  }

  // Runs the client's callback, if there is one: the title mixes a frame and submits it before it returns.
  bool CallClient() {
    uint32_t callback, context_block;
    {
      std::lock_guard lock(mutex_);
      if (!callback_ || quiet_) return false;
      callback = callback_;
      context_block = context_block_;
      in_callback_ = true;
    }
    // Also when the kernel unwinds the thread out of the callback (Stop).
    rex::ScopeGuard done([this] {
      t_in_callback = false;
      {
        std::lock_guard lock(mutex_);
        in_callback_ = false;
      }
      callback_done_.notify_all();
    });
    t_in_callback = true;
    const uint64_t args[] = {context_block};
    host::RunGuest(callback, args, 1);
    return true;
  }

  // The frame the title submitted, or silence.
  bool TakeFrame(StereoFrame& frame) {
    std::lock_guard lock(mutex_);
    if (!has_pending_) {
      frame.fill(0.0f);
      return false;
    }
    frame = pending_;
    has_pending_ = false;
    return true;
  }

  std::mutex start_mutex_;
  rex::ScopeGuard thread_;
  bool started_ = false;

  std::mutex mutex_;
  std::condition_variable callback_done_;
  uint32_t callback_ = 0;       // 0 while no client is registered
  uint32_t context_block_ = 0;  // guest word holding the client's context
  bool in_callback_ = false;
  bool quiet_ = false;  // from Quiesce to Stop: the callback is not called
  StereoFrame pending_{};
  bool has_pending_ = false;
  float level_ = 1.0f;
  bool warned_outside_ = false;
};

Output g_output;

}  // namespace

uint32_t RegisterClient(uint32_t callback_ptr, uint32_t driver_ptr) { return g_output.Register(callback_ptr, driver_ptr); }
void UnregisterClient(uint32_t driver) { g_output.Unregister(driver); }
void SubmitFrame(uint32_t driver, uint32_t samples) { g_output.Submit(driver, samples); }
void Quiesce() { g_output.Quiesce(); }
void Stop() { g_output.Stop(); }

}  // namespace renut::audio_output
