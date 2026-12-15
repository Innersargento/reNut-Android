// The threads that make the game's sound, kept on time (see audio_threads.h).
#include "platform/audio_threads.h"

#include <dirent.h>
#include <sched.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include <rex/ppc/context.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

#include "platform/log.h"
#include "platform/settings.h"
#include "platform/thread_placement.h"

namespace renut::audio {
namespace {

constexpr int kAudioNice = -10;

// Raises a thread of this process and keeps it on the fast cores (platform/thread_placement.h).
void Raise(const char* what, pid_t tid) {
  const bool raised = setpriority(PRIO_PROCESS, id_t(tid), kAudioNice) == 0;
  const int raise_error = raised ? 0 : errno;
  const renut::cores::FastCores& fast = renut::cores::Fast();
  const bool pinned = fast.chosen && sched_setaffinity(tid, sizeof fast.set, &fast.set) == 0;
  if (raised) {
    REXLOG_CAT_INFO(rex::log::renut, "Renut: audio thread '{}' (tid {}) at nice {}{}", what, tid, kAudioNice,
                    pinned ? ", kept on the " + std::to_string(fast.chosen) + " fast cores of " + std::to_string(fast.cores)
                           : std::string());
  } else {
    REXLOG_CAT_WARN(rex::log::renut, "Renut: audio thread '{}' (tid {}) could not be raised: errno {}", what, tid,
                    raise_error);
  }
}

bool Enabled() { return renut::GetSettings().audio_threads_boost.Get(); }

// The calling thread, once.
void RaiseCurrent(const char* what) {
  thread_local bool done = false;
  if (done) return;
  done = true;
  if (Enabled()) Raise(what, gettid());
}

// A thread of the SDK found by the name it gave itself (the kernel keeps 15 characters of it).
void RaiseNamed(const char* name) {
  DIR* dir = opendir("/proc/self/task");
  if (!dir) return;
  const size_t length = std::strlen(name);
  while (dirent* entry = readdir(dir)) {
    const pid_t tid = pid_t(std::atoi(entry->d_name));
    if (tid <= 0) continue;
    char path[64];
    std::snprintf(path, sizeof path, "/proc/self/task/%d/comm", tid);
    FILE* file = std::fopen(path, "r");
    if (!file) continue;
    char comm[32] = {};
    const bool read = std::fgets(comm, sizeof comm, file) != nullptr;
    std::fclose(file);
    if (read && std::strncmp(comm, name, length) == 0) Raise(name, tid);
  }
  closedir(dir);
}

}  // namespace

void RaiseOutputThreads() {
  RaiseCurrent("audio output");
  if (Enabled()) RaiseNamed("XMA Decoder");
}

}  // namespace renut::audio

// The game's mixer threads (made by its audio engine, sub_82664680, one per hardware thread it is given): the
// leader, whom the render callback wakes for a frame, and the workers it shares the frame with.
extern "C" void __imp__sub_82664508(PPCContext& __restrict, uint8_t*);
extern "C" void __imp__sub_826645D0(PPCContext& __restrict, uint8_t*);
REX_HOOK_RAW(sub_82664508) {
  renut::audio::RaiseCurrent("mixer");
  __imp__sub_82664508(ctx, base);
}
REX_HOOK_RAW(sub_826645D0) {
  renut::audio::RaiseCurrent("mixer worker");
  __imp__sub_826645D0(ctx, base);
}
