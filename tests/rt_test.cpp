// Tests for the ray tracer (src/rt/).
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <rt/bvh.h>
#include <rt/job_pool.h>
#include <rt/scene.h>
#include <rt/trace.h>
#include <world/chunk.h>
#include <world/chunk_mesh.h>
#include <world/props.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iostream>
#include <memory>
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

// The maze round one chunk, as the ray tracer sees it and as the GPU draws it: 4 x 4 chunks, from 2 chunks before
// `origin` to 1 after it along x and along z, which a scene's 64 x 64 cells cover exactly. Positions are measured
// from origin's corner. The GPU's view is a BVH over the triangles of the chunks' meshes (the BVH is checked against
// brute force above), with the water's surface and the lilies added, as the renderer will draw them, and without
// the tops of walls, posts and pillars, which the ceiling hides (and where a ray meets both, either could be found).
struct Block {
	std::vector<ChunkLayout> layouts;
	Scene scene;
	std::vector<glm::vec3> positions;
	std::vector<glm::vec2> uvs;
	std::vector<glm::vec3> normals;
	std::vector<uint32_t> indices, opaqueIndices;    // opaque: without the water and the lilies, as for shadows
	std::vector<int> materials;                      // one per triangle of indices
	Bvh everything, opaque;
};

static void BuildBlock(uint64_t seed, ChunkCoord origin, Block &b) {
	b = Block();
	for (int cz = -2; cz <= 1; ++cz) {
		for (int cx = -2; cx <= 1; ++cx) b.layouts.push_back(GenerateChunk(seed, { origin.x + cx, origin.z + cz }));
	}
	const PropMesh lily = MakeGlassLily();
	auto add = [&](const WorldVertex *v[3], glm::vec3 offset, bool opaque) {
		for (int i = 0; i < 3; ++i) {
			b.indices.push_back((uint32_t)b.positions.size());
			if (opaque) b.opaqueIndices.push_back((uint32_t)b.positions.size());
			b.positions.push_back(v[i]->position + offset);
			b.uvs.push_back(v[i]->uv);
			b.normals.push_back(v[i]->normal);
		}
		b.materials.push_back((int)(v[0]->material + 0.5f));
	};
	for (int i = 0; i < 16; ++i) {
		const ChunkLayout &layout = b.layouts[i];
		const glm::vec3 offset = glm::vec3(i % 4 - 2, 0, i / 4 - 2) * chunkSize;
		const ChunkMesh mesh = BuildChunkMesh(layout);
		for (size_t k = 0; k < mesh.indices.size(); k += 3) {
			const WorldVertex *v[3] = { &mesh.vertices[mesh.indices[k]], &mesh.vertices[mesh.indices[k + 1]], &mesh.vertices[mesh.indices[k + 2]] };
			if (v[0]->normal.y > 0.5f && v[0]->position.y > ceilingHeight - 1e-3f) continue;
			add(v, offset, true);
		}
		for (const glm::ivec4 &p : layout.pools) {
			WorldVertex corners[4];
			const glm::vec2 lo = glm::vec2(p.x, p.y) * cellSize, hi = glm::vec2(p.z, p.w) * cellSize;
			const glm::vec2 xz[4] = { lo, glm::vec2(lo.x, hi.y), hi, glm::vec2(hi.x, lo.y) };    // counter-clockwise from above
			for (int c = 0; c < 4; ++c) corners[c] = { glm::vec3(xz[c].x, waterLevel, xz[c].y), glm::vec3(0, 1, 0), glm::vec2(0.0f), (float)Water };
			const WorldVertex *first[3] = { &corners[0], &corners[1], &corners[2] }, *second[3] = { &corners[0], &corners[2], &corners[3] };
			add(first, offset, false);
			add(second, offset, false);
		}
		for (const Prop &prop : layout.props) {
			if (prop.kind != PropKind::GlassLily) continue;    // the others are in the chunk's mesh
			const glm::vec3 at = offset + glm::vec3(prop.position.x, 0.0f, prop.position.y);
			for (size_t k = 0; k < lily.mesh.indices.size(); k += 3) {
				const WorldVertex *v[3] = { &lily.mesh.vertices[lily.mesh.indices[k]], &lily.mesh.vertices[lily.mesh.indices[k + 1]],
					&lily.mesh.vertices[lily.mesh.indices[k + 2]] };
				add(v, at, false);
			}
		}
	}
	b.everything.build(b.positions, b.indices);
	b.opaque.build(b.positions, b.opaqueIndices);
	b.scene.build(glm::ivec2(-32), [&](glm::ivec2 chunk) -> const ChunkLayout * {
		if (chunk.x < -2 || chunk.y < -2 || chunk.x > 1 || chunk.y > 1) return NULL;
		return &b.layouts[(chunk.y + 2) * 4 + chunk.x + 2];
	}, NULL);
	b.scene.propMeshes = MakePropMeshes();
}

static const char *const materialNames[materialCount] = {
	"wallpaper", "carpet", "ceiling tiles", "panel", "concrete", "pool tiles", "mirror", "wet carpet", "water", "glass", "stem",
	"creature", "painted", "glossy", "glowing"
};

// The ray tracer's walk over the grid of cells meets the same surfaces as the GPU's meshes, at the same distance,
// with the same material, normal, texture coordinates and wetness; and its shadow rays are blocked exactly when
// the meshes, less the water and the lilies, stand in the way. In blocks of the maze chosen to have every kind of
// place: the showcase room, and for three seeds a chunk of each zone with pools, lilies, mirrors and pillars.
// A quarter of the rays are aimed at lilies, pools and mirrors where there are some.
static void TestTraceMatchesMeshes() {
	struct Place {
		uint64_t seed;
		ChunkCoord origin;
	};
	std::vector<Place> places = { { 1, { 0, 0 } } };
	for (uint64_t seed = 1; seed <= 3; ++seed) {
		bool pools = false, lilies = false, mirrors = false, pillars = false, dark = false;
		for (int64_t z = -20; z <= 20; ++z) {
			for (int64_t x = -20; x <= 20; ++x) {
				if (x == 0 && z == 0) continue;
				ChunkLayout c = GenerateChunk(seed, { x, z });
				bool mirror = false;
				for (int i = 0; i < chunkCells; ++i) {
					for (int j = 0; j <= chunkCells; ++j) mirror = mirror || c.mirrorX[i][j] || c.mirrorZ[j][i];
				}
				bool use = (!pools && (pools = !c.pools.empty())) || (!lilies && (lilies = c.props.size() >= 3))
					|| (!mirrors && (mirrors = mirror)) || (!pillars && (pillars = !c.pillars.empty()))
					|| (!dark && (dark = c.zone == Zone::DarkSector));
				if (use) places.push_back({ seed, { x, z } });
			}
		}
	}

	std::mt19937 random(7);
	std::uniform_real_distribution<float> unit(0.0f, 1.0f);
	int rays = 0, hits = 0, wrong = 0, shadowRays = 0, wrongShadows = 0;
	int perMaterial[materialCount] = {};
	// The speed: each block's rays traced again, in bulk, on one thread and on the job pool's threads
	JobPool pool(JobPool::DefaultThreads());
	const int repeats = 20;
	double oneThreadSeconds = 0.0, poolSeconds = 0.0, timedRays = 0.0;
	Block block;
	for (const Place &place : places) {
		BuildBlock(place.seed, place.origin, block);
		const Scene &scene = block.scene;
		// The cells of the middle 2 x 2 chunks, where the rays start, and those with lilies, pools and mirrors
		std::vector<glm::ivec2> lilyCells, poolCells, mirrorCells;
		for (int z = -16; z < 16; ++z) {
			for (int x = -16; x < 16; ++x) {
				const Cell *c = scene.cellAt(glm::ivec2(x, z));
				if (c->propCount > 0) lilyCells.push_back(glm::ivec2(x, z));
				if (c->flags & CellBits::pool) poolCells.push_back(glm::ivec2(x, z));
				if (c->flags & (CellBits::mirrorWest | CellBits::mirrorEast | CellBits::mirrorNorth | CellBits::mirrorSouth)) mirrorCells.push_back(glm::ivec2(x, z));
			}
		}
		auto pick = [&](const std::vector<glm::ivec2> &cells) { return cells[std::uniform_int_distribution<size_t>(0, cells.size() - 1)(random)]; };
		auto jitter = [&](float size) { return glm::vec3(unit(random) - 0.5f, unit(random) - 0.5f, unit(random) - 0.5f) * size; };

		std::vector<Ray> blockRays;
		for (int n = 0; n < 4000; ++n) {
			// A target to aim at, or none
			int kind = (int)(unit(random) * 8.0f);
			glm::vec3 target;
			glm::ivec2 cell(std::uniform_int_distribution<int>(-16, 15)(random), std::uniform_int_distribution<int>(-16, 15)(random));
			if (kind == 0 && !lilyCells.empty()) {
				glm::ivec2 at = pick(lilyCells);
				const SceneProp &prop = scene.props[scene.cellAt(at)->firstProp];
				target = prop.position + glm::vec3(0.0f, 0.85f, 0.0f) + jitter(0.3f);
				cell = at + glm::ivec2(std::uniform_int_distribution<int>(-1, 1)(random), std::uniform_int_distribution<int>(-1, 1)(random));
			} else if (kind == 1 && !poolCells.empty()) {
				glm::ivec2 at = pick(poolCells);
				target = glm::vec3((at.x + unit(random)) * cellSize, -poolDepth * unit(random), (at.y + unit(random)) * cellSize);
				cell = at + glm::ivec2(std::uniform_int_distribution<int>(-2, 2)(random), std::uniform_int_distribution<int>(-2, 2)(random));
			} else if (kind == 2 && !mirrorCells.empty()) {
				glm::ivec2 at = pick(mirrorCells);
				target = glm::vec3((at.x + unit(random)) * cellSize, ceilingHeight * unit(random), (at.y + unit(random)) * cellSize);
				cell = at + glm::ivec2(std::uniform_int_distribution<int>(-1, 1)(random), std::uniform_int_distribution<int>(-1, 1)(random));
			} else {
				kind = -1;
			}
			const Cell *c = scene.cellAt(cell);
			if (c == NULL) continue;
			// Where the ray starts: within 0.9 m of the middle of the cell, clear of walls, posts and pillars, and of lilies
			bool inPool = (c->flags & CellBits::pool) != 0;
			glm::vec3 origin((cell.x + 0.5f + 0.72f * (unit(random) - 0.5f)) * cellSize, 0.0f, (cell.y + 0.5f + 0.72f * (unit(random) - 0.5f)) * cellSize);
			origin.y = inPool ? -0.4f + 3.05f * unit(random) : 0.05f + 2.6f * unit(random);
			bool clear = true;
			for (int i = 0; i < c->propCount; ++i) {
				glm::vec3 d = origin - scene.props[c->firstProp + i].position;
				if (glm::length(glm::vec2(d.x, d.z)) < 0.2f && origin.y < 1.05f) clear = false;
			}
			if (!clear) continue;
			glm::vec3 direction = kind < 0 ? RandomDirection(random) : target - origin;
			if (glm::length(direction) < 0.05f) continue;
			const Ray ray = MakeRay(origin, glm::normalize(direction));
			++rays;
			blockRays.push_back(ray);

			const float tMax = 30.0f;
			float tExpected = tMax;
			Bvh::Hit expected;
			bool expectHit = block.everything.intersect(ray, 0.0f, tExpected, expected);
			Hit hit;
			bool got = Trace(scene, ray, 0.0f, tMax, hit);
			std::string problem;
			if (got != expectHit) {
				problem = got ? "a hit where the meshes have none" : "no hit where the meshes have one";
			} else if (got) {
				++hits;
				const uint32_t *v = &block.indices[3 * expected.triangle];
				const int material = block.materials[expected.triangle];
				++perMaterial[material];
				const float b0 = 1.0f - expected.u - expected.v;
				glm::vec3 face = glm::normalize(glm::cross(block.positions[v[1]] - block.positions[v[0]], block.positions[v[2]] - block.positions[v[0]]));
				glm::vec3 normal = glm::normalize(b0 * block.normals[v[0]] + expected.u * block.normals[v[1]] + expected.v * block.normals[v[2]]);
				glm::vec2 uv = b0 * block.uvs[v[0]] + expected.u * block.uvs[v[1]] + expected.v * block.uvs[v[2]];
				if (std::fabs(hit.t - tExpected) > 1e-3f) problem = "a different distance";
				else if (hit.material != material) problem = std::string("a different material: ") + materialNames[hit.material];
				else if (glm::dot(hit.faceNormal, face) < 0.999f || glm::dot(hit.normal, normal) < 0.999f) problem = "a different normal";
				else if (material == WetCarpet && std::fabs(hit.wetness - PuddleWetness(uv)) > 1e-3f) problem = "a different wetness";
				else if (material != WetCarpet && material < Mirror && glm::length(SurfaceUV(hit) - uv) > 1e-3f) problem = "different texture coordinates";
			}
			if (!problem.empty()) {
				if (++wrong <= 5) {
					std::cout << "Ray from (" << origin.x << ", " << origin.y << ", " << origin.z << ") along (" << ray.direction.x << ", "
						<< ray.direction.y << ", " << ray.direction.z << "): " << problem << "; the meshes have "
						<< (expectHit ? materialNames[block.materials[expected.triangle]] : "nothing") << " at " << tExpected
						<< ", the tracer " << (got ? materialNames[hit.material] : "nothing") << " at " << (got ? hit.t : 0.0f) << std::endl;
				}
			}

			// A shadow ray along the same line, to a point up to 12 m away
			const float length = 0.3f + 11.7f * unit(random);
			float tShadow = length;
			Bvh::Hit shadowHit;
			bool shadowExpected = block.opaque.intersect(ray, 0.0f, tShadow, shadowHit);
			if (shadowExpected && tShadow > length - 1e-3f) continue;    // too close to call
			++shadowRays;
			if (Blocked(scene, origin, origin + ray.direction * length) != shadowExpected) ++wrongShadows;
		}

		// The block's rays again, timed: hits are counted so that the tracing cannot be left out
		std::atomic<int> found(0);
		auto traceSome = [&](size_t first, size_t last) {
			int n = 0;
			for (size_t i = first; i < last; ++i) {
				Hit hit;
				n += Trace(scene, blockRays[i], 0.0f, 30.0f, hit) ? 1 : 0;
			}
			found += n;
		};
		auto start = std::chrono::steady_clock::now();
		for (int r = 0; r < repeats; ++r) traceSome(0, blockRays.size());
		oneThreadSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		start = std::chrono::steady_clock::now();
		JobPool::Batch batch;
		const size_t perJob = 256;
		for (int r = 0; r < repeats; ++r) {
			for (size_t first = 0; first < blockRays.size(); first += perJob) {
				pool.submit(JobPool::Frame, batch, [&, first] { traceSome(first, std::min(first + perJob, blockRays.size())); });
			}
		}
		pool.wait(batch);
		poolSeconds += std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
		CHECK(found == 2 * repeats * (int)std::count_if(blockRays.begin(), blockRays.end(), [&](const Ray &ray) { Hit hit; return Trace(scene, ray, 0.0f, 30.0f, hit); }));
		timedRays += (double)repeats * blockRays.size();
	}
	std::cout << "Traced " << rays << " rays in " << places.size() << " blocks of the maze: " << hits << " hit, " << wrong
		<< " differ from the meshes; " << wrongShadows << " of " << shadowRays << " shadow rays differ" << std::endl;
	std::cout << "Speed, tracing them " << repeats << " times more (without shading): " << timedRays / oneThreadSeconds / 1e6
		<< " million rays a second on one thread, " << timedRays / poolSeconds / 1e6 << " million on " << pool.threads()
		<< " worker threads and the one waiting for them" << std::endl;
	std::cout << "Hits by material:";
	for (int m = 0; m < materialCount; ++m) std::cout << " " << materialNames[m] << " " << perMaterial[m] << (m + 1 < materialCount ? "," : "\n");
	CHECK(wrong == 0);
	CHECK(wrongShadows == 0);
	for (int m = 0; m < materialCount; ++m) CHECK(perMaterial[m] > 0 || m == Creature);    // creatures are not part of the maze
}

int main() {
	TestJobPoolRunsEverything();
	TestJobPoolPriority();
	TestBvhMatchesBruteForce();
	TestTraceMatchesMeshes();
	if (failures == 0) std::cout << "All ray tracing tests passed" << std::endl;
	return failures == 0 ? 0 : 1;
}
