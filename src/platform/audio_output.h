// The game's sound, from its render callback to the device, with the device's clock as the only clock.
//
// On the console the audio hardware asks the title for a frame (256 samples of six channels, 5.33 ms) through the
// render callback it registered (XAudioRegisterRenderDriverClient), and the title hands the mixed frame back
// (XAudioSubmitRenderDriverFrame). The SDK's audio system put a queue of mixed frames between the two (16 of them,
// 85 ms, in this app) and mixed them on AAudio's real-time thread, under locks that the game's threads also held:
// the clicks of the low-latency path, and ~100 ms from a sound to the speaker.
//
// Here the app takes those three exports over (guest/kernel_overrides.cpp) and runs no audio system of the SDK
// (RenutApp::GetRequirements). One kernel thread of the app's own (host::StartHostThread) loops: it calls the
// render callback, the title mixes and submits the frame, the frame is folded to stereo and written to an AAudio
// stream in its low-latency mode by a blocking write. The write returns once the device has room, so the device
// paces the loop, and the device's buffer is the only queue: ~16 ms to start, grown a period on each underrun the
// game's mixer causes, shrunk again after 30 s without one, and never past 85 ms (what the queue used to be). No
// code of the app runs on AAudio's real-time thread.
//
// What the SDK still provides is the guest kernel the callback runs on (its threads, events and critical sections)
// and the XMA decoder.
#pragma once
#include <cstdint>

namespace renut::audio_output {

// XAudioRegisterRenderDriverClient(callback_ptr, driver_ptr): callback_ptr holds {callback, context}; the driver
// handle goes to driver_ptr. Starts the output at the first call. Returns the status for the title (r3).
uint32_t RegisterClient(uint32_t callback_ptr, uint32_t driver_ptr);

// XAudioUnregisterRenderDriverClient(driver). As on the console, it does not return while the client's callback
// is running (bounded at 1 s), unless it is called from that callback.
void UnregisterClient(uint32_t driver);

// XAudioSubmitRenderDriverFrame(driver, samples): six channels of 256 big-endian floats, one after the other.
void SubmitFrame(uint32_t driver, uint32_t samples);

// Stops asking the title for frames, and waits (bounded at 1 s) for the callback running to return. At the app's
// teardown, while the game's mixer threads still run: a callback waits for them.
void Quiesce();

// Stops the output and closes the device. At the app's teardown, once the game's threads are stopped and before
// the title unloads. A later RegisterClient starts it again.
void Stop();

}  // namespace renut::audio_output
