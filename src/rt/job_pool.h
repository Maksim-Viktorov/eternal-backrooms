#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

// Worker threads for the ray tracer. A job has one of two priorities: frame work, which this frame waits for
// (the tiles of the specular layer), and background work, which only fills the gaps (the light probes).
// A free worker always takes a frame job first, if there is one.
//
// A Batch counts the unfinished jobs of one piece of work, so that a thread can wait for exactly those.
class JobPool {
public:
	enum Priority { Frame, Background };

	class Batch {
	public:
		bool done() const { return remaining_.load() == 0; }
	private:
		friend class JobPool;
		std::atomic<int> remaining_{ 0 };
	};

	explicit JobPool(int threads);    // at least 1
	~JobPool();                       // jobs that have not started yet are dropped
	JobPool(const JobPool &) = delete;
	JobPool &operator=(const JobPool &) = delete;

	int threads() const { return (int)workers_.size(); }

	// Run `job` on a worker, as part of `batch`, which must live until the job has run
	void submit(Priority priority, Batch &batch, std::function<void()> job);

	// Return once every job of `batch` has run. Meanwhile the waiting thread runs frame jobs itself, so it helps
	// instead of sitting idle.
	void wait(Batch &batch);

	// Workers for this computer: every hardware thread but four, which are left for the main thread,
	// the chunk builder, the sound and the screen recorder
	static int DefaultThreads();

private:
	struct Job {
		Batch *batch;
		std::function<void()> run;
	};

	void work();                     // a worker's loop
	void finish(const Job &job);     // after running a job

	std::vector<std::thread> workers_;
	std::mutex mutex_;
	std::condition_variable wake_;        // workers wait here for jobs
	std::condition_variable finished_;    // wait() waits here for its batch, or for frame jobs to help with
	std::deque<Job> frameJobs_, backgroundJobs_;
	bool quit_ = false;
};
