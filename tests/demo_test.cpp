// Tests for the flythrough (--demo): the showcase level (src/world/showcase.cpp, assets/demo/showcase.txt), the maze
// round it, and the flight through it (src/app/flythrough.cpp, assets/demo/flythrough.txt). ctest runs this program: it
// prints every failed check and exits with 1 if any failed.

#include <app/flythrough.h>
#include <creatures/monster.h>
#include <world/chunk.h>
#include <world/props.h>
#include <world/showcase.h>

#include <cmath>
#include <cstring>
#include <deque>
#include <iostream>
#include <string>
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

static const uint64_t seed = 1;    // the flythrough's maze round the level

static bool SameLayout(const ChunkLayout &a, const ChunkLayout &b) {
	return a.coord == b.coord && a.zone == b.zone && std::memcmp(a.wallX, b.wallX, sizeof(a.wallX)) == 0
		&& std::memcmp(a.wallZ, b.wallZ, sizeof(a.wallZ)) == 0 && std::memcmp(a.cornerPost, b.cornerPost, sizeof(a.cornerPost)) == 0
		&& std::memcmp(a.mirrorX, b.mirrorX, sizeof(a.mirrorX)) == 0 && std::memcmp(a.mirrorZ, b.mirrorZ, sizeof(a.mirrorZ)) == 0
		&& std::memcmp(a.light, b.light, sizeof(a.light)) == 0 && std::memcmp(a.flicker, b.flicker, sizeof(a.flicker)) == 0
		&& a.pillars == b.pillars && a.puddles == b.puddles && a.pools == b.pools && a.props == b.props;
}

// A wall between two cells side by side, counted in cells from the level's corner (the maze must be loaded round them)
static bool WallBetween(glm::ivec2 a, glm::ivec2 b) {
	const glm::ivec2 low = glm::min(a, b);
	const ChunkLayout layout = GenerateChunk(seed, ChunkCoord{ low.x / chunkCells, low.y / chunkCells });
	const glm::ivec2 local = low % chunkCells;
	return a.y == b.y ? layout.wallX[local.y][local.x + 1] : layout.wallZ[local.y + 1][local.x];
}

// The level reads without an error
static void TestLoads(Showcase &level) {
	std::string error;
	const bool loaded = level.load(PROJECT_DIR "/assets/demo/showcase.txt", error);
	if (!loaded) std::cerr << error << std::endl;
	CHECK(loaded);
}

// The generator builds the level's chunks from it, and the maze round it as before, and every border between two
// chunks, the level's or not, is built alike from both sides, corner posts too
static void TestBordersMatch() {
	const int n = chunkCells;
	bool bordersMatch = true, cornersMatch = true;
	for (int64_t z = -2; z <= 2; ++z) {
		for (int64_t x = -2; x <= 2; ++x) {
			const ChunkLayout a = GenerateChunk(seed, { x, z }), east = GenerateChunk(seed, { x + 1, z });
			const ChunkLayout south = GenerateChunk(seed, { x, z + 1 }), southEast = GenerateChunk(seed, { x + 1, z + 1 });
			for (int i = 0; i < n; ++i) {
				if (a.wallX[i][n] != east.wallX[i][0]) bordersMatch = false;
				if (a.wallZ[n][i] != south.wallZ[0][i]) bordersMatch = false;
			}
			const bool shared = a.cornerPost[1][1];
			if (east.cornerPost[1][0] != shared || south.cornerPost[0][1] != shared || southEast.cornerPost[0][0] != shared) cornersMatch = false;
		}
	}
	CHECK(bordersMatch);
	CHECK(cornersMatch);
}

// A wall seals the level all round, so no doorway of the generator's opens into it
static void TestSealed() {
	bool sealed = true;
	for (int64_t c = 0; c < Showcase::chunks; ++c) {
		const ChunkLayout west = GenerateChunk(seed, { 0, c }), east = GenerateChunk(seed, { 1, c });
		const ChunkLayout north = GenerateChunk(seed, { c, 0 }), south = GenerateChunk(seed, { c, 1 });
		for (int i = 0; i < chunkCells; ++i) {
			if (!west.wallX[i][0] || !east.wallX[i][chunkCells] || !north.wallZ[0][i] || !south.wallZ[chunkCells][i]) sealed = false;
		}
	}
	CHECK(sealed);
}

// Every cell with a panel or a prop, and the side room without panels, can be walked to from the lobby
static void TestConnected() {
	const int n = Showcase::cells;
	std::vector<bool> reached(n * n, false);
	std::deque<glm::ivec2> queue(1, glm::ivec2(9, 10));    // in the lobby
	reached[10 * n + 9] = true;
	const glm::ivec2 sides[4] = { glm::ivec2(1, 0), glm::ivec2(-1, 0), glm::ivec2(0, 1), glm::ivec2(0, -1) };
	while (!queue.empty()) {
		const glm::ivec2 cell = queue.front();
		queue.pop_front();
		for (glm::ivec2 side : sides) {
			const glm::ivec2 next = cell + side;
			if (next.x < 0 || next.y < 0 || next.x >= n || next.y >= n || reached[next.y * n + next.x] || WallBetween(cell, next)) continue;
			reached[next.y * n + next.x] = true;
			queue.push_back(next);
		}
	}
	int rooms = 0;
	bool allReached = true;
	for (int z = 0; z < n; ++z) {
		for (int x = 0; x < n; ++x) {
			const ChunkLayout layout = GenerateChunk(seed, { x / chunkCells, z / chunkCells });
			bool used = layout.light[z % chunkCells][x % chunkCells] != Light::None;
			for (const Prop &prop : layout.props) {
				if (glm::ivec2(glm::floor(prop.position / cellSize)) == glm::ivec2(x, z) % chunkCells) used = true;
			}
			if (used && !reached[z * n + x]) allReached = false;
			if (reached[z * n + x]) ++rooms;
		}
	}
	CHECK(allReached);
	CHECK(reached[19 * n + 29]);    // the side room
	std::cout << "The level: " << rooms << " cells can be walked to, of " << n * n << std::endl;
}

// Each prop stands clear of the walls, posts and pillars, of the pools and of the other props, inside its chunk
static void TestPropsClear() {
	bool clear = true;
	auto overlap = [](const Rect &r, const Rect &t) {
		return r.min.x < t.max.x - 0.01f && t.min.x < r.max.x - 0.01f && r.min.y < t.max.y - 0.01f && t.min.y < r.max.y - 0.01f;
	};
	for (int64_t z = 0; z < Showcase::chunks; ++z) {
		for (int64_t x = 0; x < Showcase::chunks; ++x) {
			const ChunkLayout layout = GenerateChunk(seed, { x, z });
			ChunkLayout bare = layout;    // the walls, posts and pillars alone
			bare.props.clear();
			bare.pools.clear();
			const std::vector<Rect> walls = ChunkWalls(bare);
			for (size_t i = 0; i < layout.props.size(); ++i) {
				const Rect b = PropBounds(layout.props[i]);
				bool fine = b.min.x > 0.0f && b.min.y > 0.0f && b.max.x < chunkSize && b.max.y < chunkSize;
				for (const Rect &w : walls) fine = fine && !overlap(b, w);
				for (const glm::ivec4 &p : layout.pools) fine = fine && !overlap(b, Rect{ glm::vec2(p.x, p.y) * cellSize, glm::vec2(p.z, p.w) * cellSize });
				for (size_t j = 0; j < i; ++j) fine = fine && !overlap(b, PropBounds(layout.props[j]));
				if (!fine) {
					std::cerr << "Prop " << i << " of chunk (" << x << ", " << z << ") at (" << layout.props[i].position.x + x * chunkSize << ", "
					          << layout.props[i].position.y + z * chunkSize << ") m is not clear" << std::endl;
					clear = false;
				}
			}
		}
	}
	CHECK(clear);
}

// Without the level, the generator builds every chunk exactly as before
static void TestOffMeansOff(const Showcase &level) {
	UseShowcase(NULL);
	std::vector<ChunkLayout> before;
	for (int64_t z = -1; z <= 2; ++z) {
		for (int64_t x = -1; x <= 2; ++x) before.push_back(GenerateChunk(seed, { x, z }));
	}
	UseShowcase(&level);
	CHECK(!SameLayout(GenerateChunk(seed, { 0, 0 }), before[5]));    // the level's north-west chunk is not the spawn chunk
	UseShowcase(NULL);
	bool same = true;
	size_t i = 0;
	for (int64_t z = -1; z <= 2; ++z) {
		for (int64_t x = -1; x <= 2; ++x) same = same && SameLayout(GenerateChunk(seed, { x, z }), before[i++]);
	}
	CHECK(same);
	UseShowcase(&level);
}

// The flight reads without an error; its camera keeps 0.2 m from every wall, post, pillar and prop, inside the level and
// under the ceiling, at every frame at 60 frames a second, and turns smoothly: it looks at a point at least 0.3 m away,
// and turns at most 150 degrees a second; and the Hollow enters clear of the walls
static void TestFlight() {
	Flythrough flight;
	std::string error;
	const bool loaded = flight.load(PROJECT_DIR "/assets/demo/flythrough.txt", error);
	if (!loaded) std::cerr << error << std::endl;
	CHECK(loaded);
	if (!loaded) return;

	// What is solid in the level, in metres from its corner: for the camera, all but the pools, which it flies over
	std::vector<Rect> solid, forCamera;
	for (int64_t z = 0; z < Showcase::chunks; ++z) {
		for (int64_t x = 0; x < Showcase::chunks; ++x) {
			ChunkLayout layout = GenerateChunk(seed, { x, z });
			const glm::vec2 corner = glm::vec2((float)x, (float)z) * chunkSize;
			for (const Rect &r : ChunkWalls(layout)) solid.push_back(Rect{ r.min + corner, r.max + corner });
			layout.pools.clear();
			for (const Rect &r : ChunkWalls(layout)) forCamera.push_back(Rect{ r.min + corner, r.max + corner });
		}
	}
	auto distance = [](glm::vec2 p, const Rect &r) { return glm::length(glm::max(glm::max(r.min - p, p - r.max), glm::vec2(0.0f))); };

	bool clear = true, smooth = true;
	const int frames = (int)(flight.length() * 60.0f);
	glm::vec3 lastDirection(0.0f);
	for (int frame = 0; frame <= frames && clear && smooth; ++frame) {
		const float time = frame / 60.0f;
		const glm::vec3 eye = flight.eye(time), toLook = flight.look(time) - eye;
		bool fine = eye.x > 0.2f && eye.z > 0.2f && eye.x < Showcase::chunks * chunkSize - 0.2f && eye.z < Showcase::chunks * chunkSize - 0.2f
			&& eye.y > 0.1f && eye.y < ceilingHeight - 0.1f;
		for (const Rect &r : forCamera) fine = fine && distance(glm::vec2(eye.x, eye.z), r) >= 0.2f;
		if (!fine) {
			std::cerr << "At " << time << " s the camera, at (" << eye.x << ", " << eye.y << ", " << eye.z << ") m, is too near something" << std::endl;
			clear = false;
		}
		const glm::vec3 direction = glm::length(toLook) > 1e-6f ? glm::normalize(toLook) : glm::vec3(0.0f);
		const float turned = frame == 0 ? 0.0f : std::acos(glm::clamp(glm::dot(direction, lastDirection), -1.0f, 1.0f));
		if (glm::length(toLook) < 0.3f || glm::degrees(turned) * 60.0f > 150.0f) {
			std::cerr << "At " << time << " s the camera, at (" << eye.x << ", " << eye.y << ", " << eye.z << ") m, looks " << glm::length(toLook)
			          << " m ahead and turns " << glm::degrees(turned) * 60.0f << " degrees a second" << std::endl;
			smooth = false;
		}
		lastDirection = direction;
	}
	CHECK(clear);
	CHECK(smooth);

	bool hollowClear = true;
	for (const Flythrough::Action &action : flight.actions()) {
		if (action.kind != Flythrough::Action::SendHollow) continue;
		for (const Rect &r : solid) hollowClear = hollowClear && distance(action.at, r) > Monster::radius;
	}
	CHECK(hollowClear);
}

int main() {
	static Showcase level;
	TestLoads(level);
	UseShowcase(&level);
	TestBordersMatch();
	TestSealed();
	TestConnected();
	TestPropsClear();
	TestFlight();
	TestOffMeansOff(level);
	UseShowcase(NULL);
	if (failures > 0) {
		std::cerr << failures << " check(s) failed" << std::endl;
		return 1;
	}
	std::cout << "All demo tests passed" << std::endl;
	return 0;
}
