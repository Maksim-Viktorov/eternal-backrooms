#include <rt/job_pool.h>

#include <algorithm>

JobPool::JobPool(int threads) {
	for (int i = 0; i < std::max(threads, 1); ++i) workers_.emplace_back(&JobPool::work, this);
}

JobPool::~JobPool() {
	{
		std::lock_guard<std::mutex> lock(mutex_);
		quit_ = true;
		frameJobs_.clear();
		backgroundJobs_.clear();
	}
	wake_.notify_all();
	for (std::thread &worker : workers_) worker.join();
}

int JobPool::DefaultThreads() {
	int hardware = (int)std::thread::hardware_concurrency();    // 0 if it cannot tell
	return std::max(1, hardware - 4);
}

void JobPool::submit(Priority priority, Batch &batch, std::function<void()> job) {
	batch.remaining_.fetch_add(1);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		(priority == Frame ? frameJobs_ : backgroundJobs_).push_back(Job{ &batch, std::move(job) });
	}
	wake_.notify_one();
	if (priority == Frame) finished_.notify_all();    // a thread in wait() can help with it
}

void JobPool::finish(const Job &job) {
	// Counted down under the lock, so that wait() cannot miss the moment the batch is done
	std::lock_guard<std::mutex> lock(mutex_);
	if (job.batch->remaining_.fetch_sub(1) == 1) finished_.notify_all();
}

void JobPool::wait(Batch &batch) {
	std::unique_lock<std::mutex> lock(mutex_);
	while (!batch.done()) {
		if (!frameJobs_.empty()) {
			Job job = std::move(frameJobs_.front());
			frameJobs_.pop_front();
			lock.unlock();
			job.run();
			finish(job);
			lock.lock();
		} else {
			finished_.wait(lock, [&] { return batch.done() || !frameJobs_.empty(); });
		}
	}
}

void JobPool::work() {
	std::unique_lock<std::mutex> lock(mutex_);
	for (;;) {
		wake_.wait(lock, [this] { return quit_ || !frameJobs_.empty() || !backgroundJobs_.empty(); });
		if (quit_) return;
		std::deque<Job> &queue = !frameJobs_.empty() ? frameJobs_ : backgroundJobs_;
		Job job = std::move(queue.front());
		queue.pop_front();
		lock.unlock();
		job.run();
		finish(job);
		lock.lock();
	}
}
