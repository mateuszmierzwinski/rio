// SPDX-License-Identifier: MIT
//
// B1.4: static C++ on musl and libstdc++ -- an exception thrown and caught on
// another thread (unwinding through libgcc_eh), std::thread and std::mutex,
// and a std::string built across them. Exits 0 only when all of it worked.
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

// worker throws, catches, and records what it caught under the mutex.
void worker(int id, std::mutex &mu, std::vector<std::string> &seen)
{
	try {
		throw std::runtime_error("thread " + std::to_string(id));
	} catch (const std::exception &e) {
		std::lock_guard<std::mutex> lock(mu);
		seen.push_back(e.what());
	}
}

}  // namespace

int main()
{
	std::mutex mu;
	std::vector<std::string> seen;
	std::vector<std::thread> threads;

	for (int i = 0; i < 4; i++)
		threads.emplace_back(worker, i, std::ref(mu), std::ref(seen));
	for (auto &t : threads)
		t.join();
	std::cout << "hello from C++: " << seen.size() << " exceptions caught on 4 threads\n";
	return seen.size() == 4 ? 0 : 1;
}
