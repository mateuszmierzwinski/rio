// SPDX-License-Identifier: MIT
//
// The dlopen'd half of tests/cxx (plan B3a.2): a static constructor that must
// run when the library is loaded, a function that throws across the library
// boundary, and a thread_local whose destructor must run at each thread's exit.
#include <atomic>
#include <stdexcept>
#include <string>

namespace {

// ctor_ran is set by a static object's constructor at load time.
bool ctor_ran = false;

struct LoadTimeInit {
	LoadTimeInit() { ctor_ran = true; }
};
LoadTimeInit load_time_init;

// destructions counts thread_local destructors that ran.
std::atomic<int> destructions{0};

struct PerThread {
	int touched = 0;
	~PerThread() { destructions.fetch_add(1); }
};
thread_local PerThread per_thread;

}  // namespace

extern "C" {

// plugin_ctor_ran reports whether the static constructor ran at dlopen.
bool plugin_ctor_ran() { return ctor_ran; }

// plugin_throw throws a std::runtime_error out of this library.
void plugin_throw(int code)
{
	throw std::runtime_error("thrown in the plugin, code " + std::to_string(code));
}

// plugin_touch_thread_local touches this thread's thread_local (constructing it).
void plugin_touch_thread_local() { per_thread.touched++; }

// plugin_destructions is how many thread_local destructors have run.
int plugin_destructions() { return destructions.load(); }
}
