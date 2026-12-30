// Force-included into the SDK's crash_posix.cpp and host_file_posix.cpp on Android (CMakeLists.txt). They call
// functions bionic only has in later API levels than the app's minimum (29); those are declared here, so the
// SDK stays as released.
#pragma once

// renameat2 is in bionic from API 30.
#include <fcntl.h>
#include <linux/fs.h>
#include <sys/syscall.h>
#include <unistd.h>
static inline int renameat2(int old_dir, const char* old_path, int new_dir, const char* new_path,
                            unsigned flags) {
  return int(syscall(__NR_renameat2, old_dir, old_path, new_dir, new_path, flags));
}

// backtrace() is in bionic from API 33. Frames come from the unwinder.
#include <unwind.h>
struct RenutBacktraceState {
  void** frames;
  int capacity;
  int count;
};
static inline _Unwind_Reason_Code renut_backtrace_step(_Unwind_Context* context, void* argument) {
  auto* state = static_cast<RenutBacktraceState*>(argument);
  if (state->count >= state->capacity) return _URC_END_OF_STACK;
  const uintptr_t pc = _Unwind_GetIP(context);
  if (pc) state->frames[state->count++] = reinterpret_cast<void*>(pc);
  return _URC_NO_REASON;
}
static inline int backtrace(void** frames, int capacity) {
  RenutBacktraceState state{frames, capacity, 0};
  _Unwind_Backtrace(renut_backtrace_step, &state);
  return state.count;
}
