// Tests for the ray tracer (src/rt/).
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <rt/job_pool.h>

#include <atomic>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>

static int failures = 0;

// Not assert(), because the Release build turns assert() off
#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			std::cerr << __FILE__ << ":" << __LINE__ << ": failed: " #condition << std::endl; \
			++failures; \
		} \
	} while (0)

// Every job runs exactly once, in both priorities, and wait() returns only when its batch is done
static void TestJobPoolRunsEverything() {
	JobPool pool(4);
	CHECK(pool.threads() == 4);
	std::atomic<int> frameRuns(0), backgroundRuns(0);
	JobPool::Batch frame, background;
	for (int i = 0; i < 2000; ++i) {
		pool.submit(JobPool::Background, background, [&] { ++backgroundRuns; });
		pool.submit(JobPool::Frame, frame, [&] { ++frameRuns; });
	}
	pool.wait(frame);
	CHECK(frame.done());
	CHECK(frameRuns == 2000);
	pool.wait(background);
	CHECK(backgroundRuns == 2000);
}

// A free worker takes frame jobs before background jobs, even background jobs that were given first
static void TestJobPoolPriority() {
	JobPool pool(1);
	std::atomic<bool> open(false);
	std::mutex mutex;
	std::string order;
	JobPool::Batch gate, jobs;
	pool.submit(JobPool::Frame, gate, [&] { while (!open) std::this_thread::yield(); });    // holds the one worker
	for (int i = 0; i < 5; ++i) {
		pool.submit(JobPool::Background, jobs, [&] { std::lock_guard<std::mutex> lock(mutex); order += 'b'; });
	}
	for (int i = 0; i < 5; ++i) {
		pool.submit(JobPool::Frame, jobs, [&] { std::lock_guard<std::mutex> lock(mutex); order += 'f'; });
	}
	open = true;
	// Not pool.wait(), which would run frame jobs on this thread too
	while (!jobs.done()) std::this_thread::yield();
	CHECK(order == "fffffbbbbb");
}

int main() {
	TestJobPoolRunsEverything();
	TestJobPoolPriority();
	if (failures == 0) std::cout << "All ray tracing tests passed" << std::endl;
	return failures == 0 ? 0 : 1;
}
