// The threads that make the game's sound, kept on time.
//
// RexGlue 0.11 runs every guest thread at the host's normal priority (runtime.ignore_thread_priorities is on by
// default). The title's mixer costs a large share of a core for every 5.33 ms frame it makes; at normal priority,
// next to the pipeline compiles and the GPU backend, it fell behind the device, and the device played the gaps
// as silence: the crackling after the bump.
//
// So the threads that the next frame waits on are raised to nice -10 (Android's own audio threads run at -16 and
// -19) and kept on the fast cores: the game's mixer threads (leader sub_82664508 and workers sub_826645D0, hooked
// at their entry), the app's audio output thread (audio_output.h), which runs the title's render callback, and
// the SDK's XMA decoder.
#pragma once

namespace renut::audio {

// From the audio output thread, at its start: raises it and the SDK's XMA decoder.
void RaiseOutputThreads();

}  // namespace renut::audio
