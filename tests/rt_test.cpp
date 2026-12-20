// Tests for the ray tracer (src/rt/).
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <rt/bvh.h>
#include <rt/job_pool.h>

#include <atomic>
#include <cmath>
#include <iostream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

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

// A random direction, evenly spread over the sphere
static glm::vec3 RandomDirection(std::mt19937 &random) {
	std::uniform_real_distribution<float> uniform(-1.0f, 1.0f);
	for (;;) {
		glm::vec3 d(uniform(random), uniform(random), uniform(random));
		float length = glm::length(d);
		if (length > 0.1f && length <= 1.0f) return d / length;
	}
}

// The BVH finds the same nearest triangle as testing every triangle, on random rays through a soup of random
// triangles and a grid of flat, axis-aligned squares (whose boxes have no thickness at all)
static void TestBvhMatchesBruteForce() {
	std::mt19937 random(5);
	std::uniform_real_distribution<float> unit(0.0f, 1.0f);
	std::vector<glm::vec3> positions;
	std::vector<uint32_t> indices;
	for (int i = 0; i < 600; ++i) {
		glm::vec3 centre(unit(random), unit(random), unit(random));
		for (int k = 0; k < 3; ++k) {
			positions.push_back(centre + 0.08f * glm::vec3(unit(random) - 0.5f, unit(random) - 0.5f, unit(random) - 0.5f));
			indices.push_back((uint32_t)positions.size() - 1);
		}
	}
	for (int i = 0; i < 6; ++i) {
		for (int j = 0; j < 6; ++j) {
			uint32_t first = (uint32_t)positions.size();
			glm::vec3 corner(i * 0.2f, 0.5f, j * 0.2f);
			positions.push_back(corner);
			positions.push_back(corner + glm::vec3(0.15f, 0.0f, 0.0f));
			positions.push_back(corner + glm::vec3(0.15f, 0.0f, 0.15f));
			positions.push_back(corner + glm::vec3(0.0f, 0.0f, 0.15f));
			for (uint32_t k : { 0u, 1u, 2u, 0u, 2u, 3u }) indices.push_back(first + k);
		}
	}
	Bvh bvh;
	bvh.build(positions, indices);

	int rays = 0, hits = 0, wrong = 0;
	for (int i = 0; i < 20000; ++i) {
		glm::vec3 origin = glm::vec3(unit(random), unit(random), unit(random)) * 1.6f - 0.3f;
		Ray ray = MakeRay(origin, RandomDirection(random));
		if (i % 10 == 0) ray = MakeRay(origin, glm::vec3(0.0f, i % 20 == 0 ? 1.0f : -1.0f, 0.0f));    // along an axis
		float tMax = 10.0f;
		Bvh::Hit hit;
		bool found = bvh.intersect(ray, 0.0f, tMax, hit);

		float bestT = 10.0f;
		bool bruteFound = false;
		for (size_t k = 0; k < indices.size(); k += 3) {
			glm::vec3 a = positions[indices[k]], b = positions[indices[k + 1]], c = positions[indices[k + 2]];
			float t, u, v;
			if (HitsTriangle(ray, a, b - a, c - a, t, u, v) && t >= 0.0f && t < bestT) {
				bestT = t;
				bruteFound = true;
			}
		}
		++rays;
		if (found) ++hits;
		if (found != bruteFound || (found && std::fabs(hit.t - bestT) > 1e-6f)) ++wrong;
	}
	std::cout << "BVH: " << bvh.nodeCount() << " boxes, " << bvh.depth() << " levels; " << hits << " of " << rays
		<< " random rays hit, " << wrong << " differ from testing every triangle" << std::endl;
	CHECK(hits > rays / 10);
	CHECK(wrong == 0);
}

int main() {
	TestJobPoolRunsEverything();
	TestJobPoolPriority();
	TestBvhMatchesBruteForce();
	if (failures == 0) std::cout << "All ray tracing tests passed" << std::endl;
	return failures == 0 ? 0 : 1;
}
