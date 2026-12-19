// SPDX-License-Identifier: MIT
//
// tests/cxx (plan B3a.2): what the C++ runtime asks of a kernel, checked from a
// program. Each check prints one deterministic line, "ok <name>" or
// "FAIL <name>: why", so a Linux run (B3a.3) and a minikern run (B3a.4) can be
// compared with diff. Exit 0 only when every check passed.
//
//   cxx_test [path/to/libplugin.so]   (default: next to the program)
#include <dlfcn.h>

#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <iostream>
#include <map>
#include <mutex>
#include <queue>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

int failures = 0;

// report prints one check's line and counts a failure.
void report(const std::string &name, bool ok, const std::string &why = "")
{
	if (ok) {
		std::cout << "ok " << name << "\n";
		return;
	}
	std::cout << "FAIL " << name << ": " << why << "\n";
	failures++;
}

// Plugin is the library's entry points, found with dlsym.
struct Plugin {
	void *handle = nullptr;
	bool (*ctor_ran)() = nullptr;
	void (*throw_it)(int) = nullptr;
	void (*touch)() = nullptr;
	int (*destructions)() = nullptr;
};

// sym looks up name in h and casts it to the pointer type T.
template <typename T> T sym(void *h, const char *name) { return reinterpret_cast<T>(dlsym(h, name)); }

// load opens the plugin and resolves its four functions.
bool load(const std::string &path, Plugin &p)
{
	p.handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
	if (!p.handle)
		return false;
	p.ctor_ran = sym<bool (*)()>(p.handle, "plugin_ctor_ran");
	p.throw_it = sym<void (*)(int)>(p.handle, "plugin_throw");
	p.touch = sym<void (*)()>(p.handle, "plugin_touch_thread_local");
	p.destructions = sym<int (*)()>(p.handle, "plugin_destructions");
	return p.ctor_ran && p.throw_it && p.touch && p.destructions;
}

// check_exception_across_dlopen throws in the plugin and catches here.
void check_exception_across_dlopen(const Plugin &p)
{
	std::string caught;
	try {
		p.throw_it(42);
	} catch (const std::runtime_error &e) {
		caught = e.what();
	} catch (...) {
		caught = "an exception of another type";
	}
	report("exception-across-dlopen", caught == "thrown in the plugin, code 42", caught);
}

// check_thread_local_destructors runs 8 threads that each construct the
// plugin's thread_local; all 8 destructors must have run after the joins.
void check_thread_local_destructors(const Plugin &p)
{
	const int before = p.destructions();
	std::vector<std::thread> threads;
	for (int i = 0; i < 8; i++)
		threads.emplace_back([&p] { p.touch(); });
	for (auto &t : threads)
		t.join();
	const int ran = p.destructions() - before;
	report("thread-local-destructors", ran == 8, std::to_string(ran) + " of 8 ran");
}

// check_condvar_stress passes 20000 numbers through a bounded queue from four
// producers to four consumers under a mutex and two condition variables; the
// consumers' sum must be the producers'.
void check_condvar_stress()
{
	std::mutex mu;
	std::condition_variable not_empty, not_full;
	std::queue<long> q;
	long sum = 0;
	int done_producers = 0;
	auto produce = [&](int id) {
		for (long i = 0; i < 5000; i++) {
			std::unique_lock<std::mutex> lock(mu);
			not_full.wait(lock, [&] { return q.size() < 64; });
			q.push(i * 4 + id);
			not_empty.notify_one();
		}
		std::lock_guard<std::mutex> lock(mu);
		done_producers++;
		not_empty.notify_all();
	};
	auto consume = [&] {
		for (;;) {
			std::unique_lock<std::mutex> lock(mu);
			not_empty.wait(lock, [&] { return !q.empty() || done_producers == 4; });
			if (q.empty())
				return;
			sum += q.front();
			q.pop();
			not_full.notify_one();
		}
	};
	std::vector<std::thread> threads;
	for (int i = 0; i < 4; i++)
		threads.emplace_back(produce, i);
	for (int i = 0; i < 4; i++)
		threads.emplace_back(consume);
	for (auto &t : threads)
		t.join();
	const long want = 20000L * 19999L / 2L;  // every value 0..19999 once
	report("condvar-stress", sum == want, std::to_string(sum) + " != " + std::to_string(want));
}

// check_stl exercises string, vector + sort, map, unordered_map and streams.
void check_stl()
{
	std::vector<std::string> words{"pear", "apple", "fig", "apple", "kiwi"};
	std::sort(words.begin(), words.end());
	std::unordered_map<std::string, int> counts;
	for (const auto &w : words)
		counts[w]++;
	std::map<int, std::string, std::greater<int>> by_len;
	for (const auto &w : words)
		by_len[static_cast<int>(w.size())] = w;
	std::ostringstream out;
	out << words.front() << "," << counts["apple"] << "," << by_len.begin()->second << ","
	    << std::hex << 255 << std::dec << "," << std::to_string(3.5);
	report("stl", out.str() == "apple,2,apple,ff,3.500000", out.str());
}

// plugin_path is argv[1], or libplugin.so next to the program.
std::string plugin_path(int argc, char **argv)
{
	if (argc > 1)
		return argv[1];
	std::string self = argv[0];
	const auto slash = self.rfind('/');
	return (slash == std::string::npos ? std::string(".") : self.substr(0, slash)) + "/libplugin.so";
}

}  // namespace

int main(int argc, char **argv)
{
	Plugin p;
	const bool loaded = load(plugin_path(argc, argv), p);
	const char *why = loaded ? nullptr : dlerror();  // once: asking clears it
	report("dlopen", loaded, loaded ? "" : (why ? why : "symbols missing"));
	if (loaded) {
		report("static-ctor-in-dlopen", p.ctor_ran(), "the plugin's static constructor did not run");
		check_exception_across_dlopen(p);
		check_thread_local_destructors(p);
	}
	check_condvar_stress();
	check_stl();
	std::cout << (failures ? "cxx_test: FAIL" : "cxx_test: PASS") << "\n";
	return failures ? 1 : 0;
}
