// Tests for the maze generator (src/world/hash.h and src/world/chunk.cpp).
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <world/chunk.h>
#include <world/chunk_mesh.h>
#include <world/hash.h>
#include <world/props.h>
#include <app/player.h>    // playerRadius

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <map>
#include <utility>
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

// Chunks near the start, with negative coordinates, a teleport away (25,000 chunks is 1,000,000 m) and very far away
static const ChunkCoord testCoords[] = {
	{ 0, 0 }, { 1, 0 }, { -1, -1 }, { -7, 3 }, { 25000, 0 }, { 25000, -1 }, { 1000000000000000LL, -999999999999LL },
};

static bool SameLayout(const ChunkLayout &a, const ChunkLayout &b) {
	return a.coord == b.coord && a.zone == b.zone
		&& std::memcmp(a.wallX, b.wallX, sizeof a.wallX) == 0
		&& std::memcmp(a.wallZ, b.wallZ, sizeof a.wallZ) == 0
		&& std::memcmp(a.cornerPost, b.cornerPost, sizeof a.cornerPost) == 0
		&& std::memcmp(a.light, b.light, sizeof a.light) == 0
		&& std::memcmp(a.flicker, b.flicker, sizeof a.flicker) == 0
		&& a.pillars == b.pillars
		&& std::memcmp(a.mirrorX, b.mirrorX, sizeof a.mirrorX) == 0
		&& std::memcmp(a.mirrorZ, b.mirrorZ, sizeof a.mirrorZ) == 0
		&& a.puddles == b.puddles
		&& a.pools == b.pools
		&& a.props == b.props;
}

// Rounding down also for negative numbers, and value noise that stays in [0, 1) and changes gradually
static void TestHashAndNoise() {
	CHECK(FloorDiv(7, 4) == 1);
	CHECK(FloorDiv(-1, 4) == -1);
	CHECK(FloorDiv(-4, 4) == -1);
	CHECK(FloorDiv(-5, 4) == -2);
	CHECK(Hash(1, 2, 3, Purpose::Rooms) != Hash(1, 3, 2, Purpose::Rooms));
	CHECK(Hash(1, 2, 3, Purpose::Rooms) != Hash(1, 2, 3, Purpose::Lights));
	bool inRange = true, gradual = true;
	for (int64_t x = -50; x < 50; ++x) {
		float a = ValueNoise(7, x, 5, 3, Purpose::ZoneGrowth);
		float b = ValueNoise(7, x + 1, 5, 3, Purpose::ZoneGrowth);
		if (a < 0.0f || a >= 1.0f) inRange = false;
		if (std::abs(b - a) > 0.75f) gradual = false;    // one step is at most 3/4 of the way between two lattice values
	}
	CHECK(inRange);
	CHECK(gradual);
}

// The same seed and coordinates always give the same chunk
static void TestDeterminism() {
	for (uint64_t seed = 1; seed <= 50; ++seed) {
		for (ChunkCoord c : testCoords) CHECK(SameLayout(GenerateChunk(seed, c), GenerateChunk(seed, c)));
	}
	// A different seed gives a different chunk
	CHECK(!SameLayout(GenerateChunk(1, { 3, 3 }), GenerateChunk(2, { 3, 3 })));
}

// Neighbouring chunks build the same wall along their shared border, and agree about the posts at shared corners
static void TestBordersMatch() {
	const int n = chunkCells;
	bool bordersMatch = true, cornersMatch = true;
	for (uint64_t seed = 1; seed <= 200; ++seed) {
		for (ChunkCoord c : testCoords) {
			ChunkLayout a = GenerateChunk(seed, c);
			ChunkLayout east = GenerateChunk(seed, { c.x + 1, c.z });
			ChunkLayout south = GenerateChunk(seed, { c.x, c.z + 1 });
			ChunkLayout southEast = GenerateChunk(seed, { c.x + 1, c.z + 1 });
			for (int i = 0; i < n; ++i) {
				if (a.wallX[i][n] != east.wallX[i][0]) bordersMatch = false;
				if (a.wallZ[n][i] != south.wallZ[0][i]) bordersMatch = false;
			}
			bool shared = a.cornerPost[1][1];
			if (east.cornerPost[1][0] != shared || south.cornerPost[0][1] != shared || southEast.cornerPost[0][0] != shared) cornersMatch = false;
			if (a.cornerPost[0][1] != east.cornerPost[0][0] || a.cornerPost[1][0] != south.cornerPost[0][0]) cornersMatch = false;
		}
	}
	CHECK(bordersMatch);
	CHECK(cornersMatch);
}

// A border is open only between two pillar halls. Otherwise its first and last cells have walls,
// and it has at least two doorways, never side by side.
static void TestBorderRules() {
	const int n = chunkCells;
	bool ok = true;
	int openBorders = 0;
	for (uint64_t seed = 1; seed <= 100; ++seed) {
		for (int64_t x = -6; x <= 6; ++x) {
			for (int64_t z = -6; z <= 6; ++z) {
				ChunkLayout a = GenerateChunk(seed, { x, z });
				bool hall = a.zone == Zone::PillarHall && ZoneAt(seed, { x - 1, z }) == Zone::PillarHall;
				int doorways = 0;
				bool sideBySide = false;
				for (int i = 0; i < n; ++i) {
					if (!a.wallX[i][0]) ++doorways;
					if (i > 0 && !a.wallX[i][0] && !a.wallX[i - 1][0]) sideBySide = true;
				}
				if (hall) {
					++openBorders;
					if (doorways != n) ok = false;
				} else if (a.wallX[0][0] == false || a.wallX[n - 1][0] == false || doorways < 2 || sideBySide) {
					ok = false;
				}
			}
		}
	}
	CHECK(ok);
	CHECK(openBorders > 0);    // the test did see some open borders
}

// Every cell of a 7 x 7 block of chunks that is not in a pool can be reached from every other, for 1,000 seeds.
// (The maze is connected everywhere: each chunk is connected inside, every border has a doorway, and a pool leaves
// a ring of floor round it.)
static void TestReachability() {
	const int n = chunkCells, blocks = 7, size = blocks * n;
	int unreachableSeeds = 0;
	std::vector<ChunkLayout> chunks(blocks * blocks);
	std::vector<char> seen(size * size);
	std::vector<int> stack;
	for (uint64_t seed = 1; seed <= 1000; ++seed) {
		for (int bz = 0; bz < blocks; ++bz) {
			for (int bx = 0; bx < blocks; ++bx) chunks[bz * blocks + bx] = GenerateChunk(seed, { bx - 3, bz - 3 });
		}
		// Flood fill over cells, from the first cell. A step to the next cell needs the edge between them to be open,
		// and the next cell not to be in a pool. Pool cells are marked as seen from the start, so they are never entered.
		std::fill(seen.begin(), seen.end(), 0);
		int dry = 0;
		for (int cell = 0; cell < size * size; ++cell) {
			int gx = cell % size, gz = cell / size;
			if (PoolAt(chunks[(gz / n) * blocks + gx / n], gx % n, gz % n)) seen[cell] = 2;
			else ++dry;
		}
		stack.assign(1, 0);
		if (seen[0] != 0) continue;    // the first cell is never in a pool, as pools stay off the borders
		seen[0] = 1;
		int reached = 1;
		while (!stack.empty()) {
			int cell = stack.back();
			stack.pop_back();
			int gx = cell % size, gz = cell / size;
			const ChunkLayout &c = chunks[(gz / n) * blocks + gx / n];
			int x = gx % n, z = gz % n;
			int next[4] = { -1, -1, -1, -1 };
			if (gx + 1 < size && !c.wallX[z][x + 1]) next[0] = cell + 1;
			if (gx > 0 && !c.wallX[z][x]) next[1] = cell - 1;
			if (gz + 1 < size && !c.wallZ[z + 1][x]) next[2] = cell + size;
			if (gz > 0 && !c.wallZ[z][x]) next[3] = cell - size;
			for (int k = 0; k < 4; ++k) {
				if (next[k] >= 0 && !seen[next[k]]) {
					seen[next[k]] = 1;
					++reached;
					stack.push_back(next[k]);
				}
			}
		}
		if (reached != dry) ++unreachableSeeds;
	}
	CHECK(unreachableSeeds == 0);
}

// The walls of a 2 x 2 block of chunks, in metres from the block's corner
static std::vector<Rect> BlockWalls(const ChunkLayout chunks[2][2]) {
	std::vector<Rect> walls;
	for (int bz = 0; bz < 2; ++bz) {
		for (int bx = 0; bx < 2; ++bx) {
			glm::vec2 offset(bx * chunkSize, bz * chunkSize);
			for (Rect r : ChunkWalls(chunks[bz][bx])) walls.push_back({ r.min + offset, r.max + offset });
		}
	}
	return walls;
}

// The collision rectangles match the layout: a player walking straight from the middle of a cell to the middle
// of the next one gets there exactly when the edge between them is open and neither cell is in a pool, also across
// chunk borders and between pillars. And the middle of every cell outside the pools is free, so a teleport can always
// land there.
static void TestWalkingMatchesLayout() {
	const int n = chunkCells, size = 2 * n;
	int walks = 0, wrongOpen = 0, wrongClosed = 0, blockedCentres = 0;
	bool sawPillars = false, sawPools = false, sawProps = false;
	for (uint64_t seed = 1; seed <= 12; ++seed) {
		for (ChunkCoord origin : { ChunkCoord{ -1, -1 }, ChunkCoord{ 4, 9 }, ChunkCoord{ 25000, 0 } }) {
			ChunkLayout chunks[2][2];
			for (int bz = 0; bz < 2; ++bz) {
				for (int bx = 0; bx < 2; ++bx) {
					chunks[bz][bx] = GenerateChunk(seed, { origin.x + bx, origin.z + bz });
					if (!chunks[bz][bx].pillars.empty()) sawPillars = true;
					if (!chunks[bz][bx].pools.empty()) sawPools = true;
					if (!chunks[bz][bx].props.empty()) sawProps = true;
				}
			}
			std::vector<Rect> walls = BlockWalls(chunks);
			for (int gz = 0; gz < size; ++gz) {
				for (int gx = 0; gx < size; ++gx) {
					const ChunkLayout &c = chunks[gz / n][gx / n];
					int x = gx % n, z = gz % n;
					glm::vec2 centre((gx + 0.5f) * cellSize, (gz + 0.5f) * cellSize);
					bool inPool = PoolAt(c, x, z);
					for (const Rect &r : walls) {
						if (!inPool && glm::length(centre - glm::clamp(centre, r.min, r.max)) < playerRadius) ++blockedCentres;
					}
					if (inPool) continue;    // nobody walks from a pool
					// Walk to the next cell in +x and in +z
					for (int dir = 0; dir < 2; ++dir) {
						if ((dir == 0 && gx + 1 >= size) || (dir == 1 && gz + 1 >= size)) continue;
						bool open = dir == 0 ? !c.wallX[z][x + 1] : !c.wallZ[z + 1][x];
						int nx = gx + 1 - dir, nz = gz + dir;    // the next cell, which must not be in a pool either
						if (PoolAt(chunks[nz / n][nx / n], nx % n, nz % n)) open = false;
						glm::vec2 step = dir == 0 ? glm::vec2(cellSize, 0.0f) : glm::vec2(0.0f, cellSize);
						// Only the walls near the path, so the test runs quickly
						std::vector<Rect> near;
						for (const Rect &r : walls) {
							glm::vec2 mid = centre + 0.5f * step;
							if (glm::length(mid - glm::clamp(mid, r.min, r.max)) < 2.0f) near.push_back(r);
						}
						glm::vec2 p = centre;
						MoveCircle(p, step, playerRadius, near);
						bool arrived = glm::length(p - (centre + step)) < 1e-3f;
						if (open && !arrived) ++wrongOpen;
						if (!open && glm::length(p - centre) > 0.5f * cellSize) ++wrongClosed;
						++walks;
					}
				}
			}
		}
	}
	CHECK(sawPillars);
	CHECK(sawPools);
	CHECK(sawProps);
	CHECK(walks > 10000);
	CHECK(wrongOpen == 0);
	CHECK(wrongClosed == 0);
	CHECK(blockedCentres == 0);
	if (wrongOpen || wrongClosed) std::cerr << "  walks through open edges that stopped: " << wrongOpen
		<< ", through walls: " << wrongClosed << std::endl;
}

// The spawn chunk always has the showcase room in its corner: empty inside, every panel working, and its two
// inner walls keep the one or two doorways they were built with (no more, because loops never take its walls out)
static void TestShowcaseRoom() {
	const int s = showcaseCells;
	bool yellow = true, empty = true, working = true, walled = true;
	for (uint64_t seed = 1; seed <= 1000; ++seed) {
		ChunkLayout c = GenerateChunk(seed, { 0, 0 });
		if (c.zone != Zone::YellowRooms) yellow = false;
		int eastDoorways = 0, southDoorways = 0;
		for (int i = 0; i < s; ++i) {
			for (int j = 1; j < s; ++j) {
				if (c.wallX[i][j] || c.wallZ[j][i]) empty = false;
			}
			for (int j = 0; j < s; ++j) {
				if (c.light[i][j] == Light::Flickering || c.light[i][j] == Light::Off) working = false;
			}
			if (!c.wallX[i][s]) ++eastDoorways;
			if (!c.wallZ[s][i]) ++southDoorways;
		}
		if (eastDoorways > 2 || southDoorways < 1 || southDoorways > 2) walled = false;
	}
	CHECK(yellow);
	CHECK(empty);
	CHECK(working);
	CHECK(walled);
}

// Pillars stand only at inside cell corners, never on a border, so no pillar is cut in two by a chunk edge
static void TestPillarsInside() {
	bool inside = true;
	int pillars = 0;
	for (uint64_t seed = 1; seed <= 20; ++seed) {
		for (int64_t z = -5; z <= 5; ++z) {
			for (int64_t x = -5; x <= 5; ++x) {
				for (const glm::ivec2 &p : GenerateChunk(seed, { x, z }).pillars) {
					++pillars;
					if (p.x < 1 || p.x > chunkCells - 1 || p.y < 1 || p.y > chunkCells - 1) inside = false;
				}
			}
		}
	}
	CHECK(pillars > 0);
	CHECK(inside);
}

// Mirrors are only on faces of walls that exist, and only on faces that look into the chunk. The showcase room
// always has one, and some chunks of the Yellow Rooms have a mirror corridor, but no other zone has mirrors.
static void TestMirrors() {
	const int n = chunkCells;
	bool onWalls = true, inward = true, showcase = true, onlyYellow = true;
	int corridors = 0, chunks = 0;
	for (uint64_t seed = 1; seed <= 20; ++seed) {
		for (int64_t z = -5; z <= 5; ++z) {
			for (int64_t x = -5; x <= 5; ++x) {
				ChunkLayout c = GenerateChunk(seed, { x, z });
				int faces = 0;
				for (int i = 0; i < n; ++i) {
					for (int j = 0; j <= n; ++j) {
						if (c.mirrorX[i][j] && !c.wallX[i][j]) onWalls = false;
						if (c.mirrorZ[j][i] && !c.wallZ[j][i]) onWalls = false;
						if ((j == 0 && ((c.mirrorX[i][j] | c.mirrorZ[j][i]) & 1)) || (j == n && ((c.mirrorX[i][j] | c.mirrorZ[j][i]) & 2))) inward = false;
						if (c.mirrorX[i][j] || c.mirrorZ[j][i]) ++faces;
					}
				}
				bool spawn = x == 0 && z == 0;
				if (spawn && faces == 0) showcase = false;
				if (!spawn && faces > 0) {
					++corridors;
					if (c.zone != Zone::YellowRooms) onlyYellow = false;
				}
				++chunks;
			}
		}
	}
	CHECK(onWalls);
	CHECK(inward);
	CHECK(showcase);
	CHECK(onlyYellow);
	CHECK(corridors > 0);
	std::cout << corridors << " of " << chunks << " chunks have a mirror corridor" << std::endl;
}

// Puddles lie on carpet only, at most one in a cell, and their wet part keeps clear of the walls round the cell
// (it is dry on a square half a wall's thickness inside the cell's edges). Their middle is wet.
static void TestPuddles() {
	bool onCarpet = true, onePerCell = true, inside = true, wetMiddle = true;
	int puddles = 0;
	for (uint64_t seed = 1; seed <= 10; ++seed) {
		for (int64_t z = -5; z <= 5; ++z) {
			for (int64_t x = -5; x <= 5; ++x) {
				ChunkLayout c = GenerateChunk(seed, { x, z });
				bool taken[chunkCells][chunkCells] = {};
				for (const Puddle &p : c.puddles) {
					++puddles;
					if (c.zone == Zone::DarkSector || c.zone == Zone::FloodedTiles) onCarpet = false;
					if (taken[p.cell.y][p.cell.x]) onePerCell = false;
					taken[p.cell.y][p.cell.x] = true;
					if (PuddleWetness(PuddleLocal(p, p.centre)) != 1.0f) wetMiddle = false;
					glm::vec2 lo = glm::vec2(p.cell) * cellSize + 0.5f * wallThickness, hi = glm::vec2(p.cell + 1) * cellSize - 0.5f * wallThickness;
					for (int i = 0; i <= 64; ++i) {
						float f = i / 64.0f;
						for (glm::vec2 q : { glm::vec2(glm::mix(lo.x, hi.x, f), lo.y), glm::vec2(glm::mix(lo.x, hi.x, f), hi.y),
							glm::vec2(lo.x, glm::mix(lo.y, hi.y, f)), glm::vec2(hi.x, glm::mix(lo.y, hi.y, f)) }) {
							if (PuddleWetness(PuddleLocal(p, q)) > 0.0f) inside = false;
						}
					}
				}
			}
		}
	}
	CHECK(puddles > 0);
	CHECK(onCarpet);
	CHECK(onePerCell);
	CHECK(inside);
	CHECK(wetMiddle);
}

// Pools are only in the Flooded Tiles, inside a room: no wall on any edge of a pool's cells, and none on the chunk's
// border, so the ring of floor round each pool is whole. From every pool cell there is a dry cell nearby to land on.
static void TestPools() {
	const int n = chunkCells;
	bool flooded = true, noWalls = true, offBorder = true, landing = true;
	int pools = 0;
	for (uint64_t seed = 1; seed <= 20; ++seed) {
		for (int64_t z = -6; z <= 6; ++z) {
			for (int64_t x = -6; x <= 6; ++x) {
				ChunkLayout c = GenerateChunk(seed, { x, z });
				for (const glm::ivec4 &p : c.pools) {
					++pools;
					if (c.zone != Zone::FloodedTiles) flooded = false;
					if (p.x < 1 || p.y < 1 || p.z > n - 1 || p.w > n - 1) offBorder = false;
					for (int cz = p.y; cz < p.w; ++cz) {
						for (int cx = p.x; cx < p.z; ++cx) {
							if (c.wallX[cz][cx] || c.wallX[cz][cx + 1] || c.wallZ[cz][cx] || c.wallZ[cz + 1][cx]) noWalls = false;
							glm::ivec2 dry = NearestDryCell(c, glm::ivec2(cx, cz));
							if (PoolAt(c, dry.x, dry.y) || glm::length(glm::vec2(dry - glm::ivec2(cx, cz))) > 4.5f) landing = false;
						}
					}
				}
			}
		}
	}
	CHECK(pools > 0);
	CHECK(flooded);
	CHECK(noWalls);
	CHECK(offBorder);
	CHECK(landing);
}

// Glass lilies stand only in the Overgrowth and the showcase room, inside their cell and clear of its walls,
// and at least 0.6 m from the lines through the middle of their cell. The other props: every kind turns up; none
// in the showcase room or a pool; each inside its cell, clear of every wall, post, pillar, pool and other prop. One
// that stands against a wall has its back 1 cm from a wall's face; any other keeps 0.4 m from the lines through the
// middle of its cell, along which the Hollow walks.
static void TestProps() {
	bool zones = true, placed = true, clear = true, againstWall = true, middleLines = true, showcase = true;
	int lilies = 0, others = 0;
	std::vector<int> kinds(propKindCount, 0);
	const float face = 0.5f * cellSize - 0.5f * wallThickness;
	for (uint64_t seed = 1; seed <= 10; ++seed) {
		for (int64_t z = -5; z <= 5; ++z) {
			for (int64_t x = -5; x <= 5; ++x) {
				ChunkLayout c = GenerateChunk(seed, { x, z });
				const std::vector<Rect> rects = ChunkWalls(c);
				const size_t firstProp = rects.size() - c.props.size();    // ChunkWalls puts the props' rectangles last
				for (size_t i = 0; i < c.props.size(); ++i) {
					const Prop &p = c.props[i];
					const glm::vec2 cell = glm::floor(p.position / cellSize), middle = (cell + 0.5f) * cellSize;
					++kinds[(int)p.kind];
					if (p.kind == PropKind::GlassLily) {
						++lilies;
						if (c.zone != Zone::Overgrowth && !(x == 0 && z == 0)) zones = false;
						glm::vec2 fromMiddle = glm::abs(p.position - middle);
						float clearance = face - glassLilyRadius;
						if (fromMiddle.x < 0.6f || fromMiddle.y < 0.6f || fromMiddle.x > clearance || fromMiddle.y > clearance) placed = false;
						continue;
					}
					++others;
					if (x == 0 && z == 0 && cell.x < showcaseCells && cell.y < showcaseCells) showcase = false;
					if (PoolAt(c, (int)cell.x, (int)cell.y)) clear = false;
					const Rect b = PropBounds(p);
					if (glm::any(glm::lessThan(b.min, middle - face)) || glm::any(glm::greaterThan(b.max, middle + face))) placed = false;
					for (size_t k = 0; k < rects.size(); ++k) {
						const Rect &r = rects[k];
						if (k == firstProp + i) continue;
						if (b.min.x < r.max.x - 0.01f && r.min.x < b.max.x - 0.01f && b.min.y < r.max.y - 0.01f && r.min.y < b.max.y - 0.01f) clear = false;
					}
					if (StandsAgainstWall(p.kind)) {
						// Its back, the footprint's -z edge, turned: 1 cm from the face of the wall behind it
						const glm::vec2 forward(std::sin(p.yaw), std::cos(p.yaw));
						const glm::vec2 back = p.position + forward * PropFootprint(p.kind).min.y;
						const glm::ivec2 i2 = glm::ivec2(cell);
						const glm::vec2 wallSide = glm::round(-forward);    // which edge of the cell is behind it
						bool wall = false;
						if (wallSide.x < 0.0f) wall = c.wallX[i2.y][i2.x];
						if (wallSide.x > 0.0f) wall = c.wallX[i2.y][i2.x + 1];
						if (wallSide.y < 0.0f) wall = c.wallZ[i2.y][i2.x];
						if (wallSide.y > 0.0f) wall = c.wallZ[i2.y + 1][i2.x];
						const float gap = face - glm::dot(back - middle, wallSide);
						if (!wall || std::fabs(gap - 0.01f) > 1e-3f) againstWall = false;
					} else {
						for (int a = 0; a < 2; ++a) {
							if (b.min[a] < middle[a] + 0.4f - 1e-4f && b.max[a] > middle[a] - 0.4f + 1e-4f) middleLines = false;
						}
					}
				}
			}
		}
	}
	CHECK(lilies > 0);
	CHECK(zones);
	CHECK(placed);
	CHECK(clear);
	CHECK(againstWall);
	CHECK(middleLines);
	CHECK(showcase);
	for (int k = 0; k < propKindCount; ++k) CHECK(kinds[k] > 0);
	std::cout << "Props in 1210 chunks of 10 seeds: " << lilies << " glass lilies and " << others << " others (";
	const char *names[propKindCount] = { "lilies", "chairs", "desks", "filing cabinets", "wet floor signs", "traffic cones", "mop buckets",
		"cardboard boxes", "water coolers", "vending machines", "televisions", "glowcaps", "tendrils", "watcher blooms" };
	for (int k = 1; k < propKindCount; ++k) std::cout << kinds[k] << " " << names[k] << (k + 1 < propKindCount ? ", " : ")\n");
}

// Each part of the glass lily's mesh (the stem, and the glass) is closed, so a ray that goes into the glass comes out
// again: every edge is shared by exactly two triangles, which cross it in opposite directions. Its triangles face
// outwards (the volume they enclose is positive), and every vertex's normal agrees with the triangles around it.
static void TestGlassLily() {
	PropMesh lily = MakeGlassLily();
	const ChunkMesh &m = lily.mesh;
	bool closed = true, outwards = true, smooth = true, finite = true, materials = true;
	for (int part = 0; part < 2; ++part) {
		size_t begin = part == 0 ? 0 : lily.opaqueIndices, end = part == 0 ? lily.opaqueIndices : m.indices.size();
		std::map<std::pair<uint32_t, uint32_t>, int> edges;
		double volume = 0.0;
		for (size_t k = begin; k < end; k += 3) {
			uint32_t v[3] = { m.indices[k], m.indices[k + 1], m.indices[k + 2] };
			glm::vec3 a = m.vertices[v[0]].position, b = m.vertices[v[1]].position, c = m.vertices[v[2]].position;
			glm::vec3 n = glm::cross(b - a, c - a);
			volume += glm::dot(a, glm::cross(b, c)) / 6.0;    // the divergence theorem, a tetrahedron at a time
			for (int i = 0; i < 3; ++i) {
				++edges[std::make_pair(v[i], v[(i + 1) % 3])];
				if (glm::dot(n, m.vertices[v[i]].normal) <= 0.0f) smooth = false;
				if (std::isnan(m.vertices[v[i]].position.x) || std::isnan(m.vertices[v[i]].normal.x)) finite = false;
				if ((int)(m.vertices[v[i]].material + 0.5f) != (part == 0 ? Stem : Glass)) materials = false;
			}
		}
		for (const auto &e : edges) {
			auto reverse = edges.find(std::make_pair(e.first.second, e.first.first));
			if (e.second != 1 || reverse == edges.end() || reverse->second != 1) closed = false;
		}
		if (volume <= 0.0) outwards = false;
		std::cout << (part == 0 ? "The lily's stem: " : "Its glass bud: ") << (end - begin) / 3 << " triangles, "
			<< volume * 1e6 << " cubic centimetres" << std::endl;
	}
	CHECK(closed);
	CHECK(outwards);
	CHECK(smooth);
	CHECK(finite);
	CHECK(materials);
}

// The chunk's mesh: every triangle faces the way its normal says (counter-clockwise from the front; the props' round
// parts are shaded smooth, so there only on the same side), none is degenerate, and nothing lies outside the chunk,
// above the ceiling or below the pools' floors
static void TestMesh() {
	bool facing = true, inside = true;
	size_t most = 0;
	for (uint64_t seed = 1; seed <= 10; ++seed) {
		for (ChunkCoord c : testCoords) {
			ChunkMesh mesh = BuildChunkMesh(GenerateChunk(seed, c));
			for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
				const WorldVertex &a = mesh.vertices[mesh.indices[i]], &b = mesh.vertices[mesh.indices[i + 1]], &d = mesh.vertices[mesh.indices[i + 2]];
				glm::vec3 n = glm::cross(b.position - a.position, d.position - a.position);
				const bool smooth = a.material >= Painted - 0.5f;
				if (glm::length(n) < 1e-7f || glm::dot(glm::normalize(n), a.normal) < (smooth ? 0.0f : 0.999f)) facing = false;
			}
			for (const WorldVertex &v : mesh.vertices) {
				glm::vec3 p = v.position;
				if (p.x < 0.0f || p.x > chunkSize || p.z < 0.0f || p.z > chunkSize || p.y < -poolDepth || p.y > ceilingHeight) inside = false;
			}
			most = std::max(most, mesh.vertices.size());
		}
	}
	CHECK(facing);
	CHECK(inside);
	std::cout << "The biggest chunk mesh has " << most << " vertices" << std::endl;
}

// Every zone turns up, the Yellow Rooms most often. Prints each zone's share, and how long a chunk takes to build.
// Steady panels are always on and dead ones always off; a flickering one is mostly on, but stutters in some spells
static void TestPanelBrightness() {
	for (int i = 0; i < 1000; ++i) {
		float t = i * 0.37f;
		CHECK(PanelBrightness(Light::On, 7, t) == 1.0f);
		CHECK(PanelBrightness(Light::Off, 7, t) == 0.0f);
		CHECK(PanelBrightness(Light::None, 7, t) == 0.0f);
	}
	for (int pattern = 0; pattern < 256; pattern += 51) {
		int on = 0, dim = 0;
		for (int frame = 0; frame < 60 * 60; ++frame) {    // a minute at 60 frames a second
			float b = PanelBrightness(Light::Flickering, (uint8_t)pattern, frame / 60.0f);
			CHECK(b == 1.0f || b == 0.08f);
			if (b == 1.0f) ++on; else ++dim;
		}
		CHECK(dim > 0 && on > dim);
	}
}

static void TestZoneShares() {
	int counts[zoneCount] = {};
	int total = 0;
	for (uint64_t seed = 1; seed <= 4; ++seed) {
		for (int64_t z = -50; z < 50; ++z) {
			for (int64_t x = -50; x < 50; ++x) {
				++counts[(int)ZoneAt(seed, { x, z })];
				++total;
			}
		}
	}
	std::cout << "Zone shares over " << total << " chunks:";
	for (int i = 0; i < zoneCount; ++i) std::cout << " " << ZoneName((Zone)i) << " " << (100 * counts[i] / total) << "%";
	std::cout << std::endl;
	for (int i = 0; i < zoneCount; ++i) CHECK(counts[i] > total / 50);    // every zone at least 2%
	for (int i = 1; i < zoneCount; ++i) CHECK(counts[0] > counts[i]);

	auto start = std::chrono::steady_clock::now();
	const int built = 2000;
	for (int i = 0; i < built; ++i) GenerateChunk(9, { i % 50, i / 50 });
	double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count() / built;
	std::cout << "Building one chunk's layout takes " << us << " microseconds" << std::endl;
}

int main() {
	TestHashAndNoise();
	TestDeterminism();
	TestBordersMatch();
	TestBorderRules();
	TestReachability();
	TestWalkingMatchesLayout();
	TestShowcaseRoom();
	TestPillarsInside();
	TestMirrors();
	TestPuddles();
	TestPools();
	TestProps();
	TestGlassLily();
	TestMesh();
	TestPanelBrightness();
	TestZoneShares();
	if (failures == 0) std::cout << "All maze tests passed" << std::endl;
	return failures == 0 ? 0 : 1;
}
