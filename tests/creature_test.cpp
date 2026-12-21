// Tests for the creatures (src/creatures/): finding the way through the maze (A*, the breadth-first reach and the line
// of sight) against simple references, and the Hollow and the encounter director on mazes generated from seeds,
// without a window.
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <anim/model.h>
#include <creatures/director.h>
#include <creatures/monster.h>
#include <creatures/moths.h>
#include <creatures/plants.h>
#include <world/chunk.h>
#include <world/hash.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <string>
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

const float dt = 1.0f / 60.0f;

// The chunks round the origin chunk, generated as the world would have them loaded. The origin can move by whole
// chunks, as the floating origin does.
struct Chunks {
	glm::ivec2 origin = glm::ivec2(0);
	std::map<std::pair<int, int>, ChunkLayout> layouts;

	Chunks(uint64_t seed, int radius) {
		for (int z = -radius; z <= radius; ++z) {
			for (int x = -radius; x <= radius; ++x) layouts[std::make_pair(x, z)] = GenerateChunk(seed, ChunkCoord{ x, z });
		}
	}
	const ChunkLayout *at(glm::ivec2 chunk) const {
		auto it = layouts.find(std::make_pair(origin.x + chunk.x, origin.y + chunk.y));
		return it != layouts.end() ? &it->second : NULL;
	}
};

// Whether a circle of the monster's size at `p` overlaps a wall, post, pillar, pool or prop (by more than 1 mm)
static bool InWall(const Maze &maze, glm::vec2 p) {
	std::vector<Rect> walls;
	maze.wallsNear(p, Monster::radius - 0.001f, walls);
	return !walls.empty();
}

// The number of steps from one cell to another through open edges, or -1 (breadth-first, a reference for A*)
static int Steps(const Maze &maze, glm::ivec2 from, glm::ivec2 to) {
	std::vector<std::pair<glm::ivec2, int>> cells;
	maze.reach(from, 100000, cells);
	for (const std::pair<glm::ivec2, int> &c : cells) {
		if (c.first == to) return c.second;
	}
	return -1;
}

// A* finds a path wherever the breadth-first search reaches, through open edges only, and as short
static void TestPaths(const Maze &maze) {
	Rng rng(7);
	int found = 0, none = 0;
	for (int i = 0; i < 300; ++i) {
		// Cells of the origin chunk and its neighbours
		const glm::ivec2 from(rng.below(3 * chunkCells) - chunkCells, rng.below(3 * chunkCells) - chunkCells);
		const glm::ivec2 to(rng.below(3 * chunkCells) - chunkCells, rng.below(3 * chunkCells) - chunkCells);
		if (!maze.walkable(from) || !maze.walkable(to)) continue;
		const int steps = Steps(maze, from, to);
		const std::vector<glm::ivec2> path = maze.findPath(from, to, 1000000);
		CHECK((steps >= 0) == !path.empty());
		if (path.empty()) {
			++none;
			continue;
		}
		CHECK(path.front() == from && path.back() == to);
		CHECK((int)path.size() - 1 == steps);
		bool connected = true;
		for (size_t k = 1; k < path.size(); ++k) connected = connected && maze.open(path[k - 1], path[k]);
		CHECK(connected);
		++found;
	}
	CHECK(found > 100);
	std::cout << "A*: " << found << " paths as short as the breadth-first search's, " << none << " pairs with no way between them" << std::endl;
}

// The breadth-first reach: no cell twice, every step count right, and every cell reached by an open edge from a cell
// one step nearer
static void TestReach(const Maze &maze) {
	const glm::ivec2 from(8, 8);
	CHECK(maze.walkable(from));
	std::vector<std::pair<glm::ivec2, int>> cells;
	maze.reach(from, 6, cells);
	std::set<std::pair<int, int>> seen;
	bool ok = true;
	for (const std::pair<glm::ivec2, int> &c : cells) {
		ok = ok && seen.insert(std::make_pair(c.first.x, c.first.y)).second && c.second <= 6;
		if (c.second == 0) continue;
		bool fromNearer = false;
		for (const std::pair<glm::ivec2, int> &d : cells) fromNearer = fromNearer || (d.second == c.second - 1 && maze.open(d.first, c.first));
		ok = ok && fromNearer && Steps(maze, from, c.first) == c.second;
	}
	CHECK(ok);
	CHECK(cells.size() > 10);
	std::cout << "Reach: " << cells.size() << " cells within 6 steps of cell (8, 8)" << std::endl;
}

// The line of sight against a reference: it is clear exactly when the line crosses none of the walls of the loaded
// chunks, every wall edge of every chunk taken as a segment
static void TestLineOfSight(const Maze &maze, const Chunks &chunks) {
	std::vector<std::pair<glm::vec2, glm::vec2>> segments;
	for (const auto &entry : chunks.layouts) {
		const ChunkLayout &l = entry.second;
		const glm::vec2 corner = glm::vec2((float)entry.first.first, (float)entry.first.second) * chunkSize;
		for (int z = 0; z < chunkCells; ++z) {
			for (int x = 0; x <= chunkCells; ++x) {
				if (l.wallX[z][x]) segments.push_back(std::make_pair(corner + glm::vec2(x, z) * cellSize, corner + glm::vec2(x, z + 1) * cellSize));
			}
		}
		for (int z = 0; z <= chunkCells; ++z) {
			for (int x = 0; x < chunkCells; ++x) {
				if (l.wallZ[z][x]) segments.push_back(std::make_pair(corner + glm::vec2(x, z) * cellSize, corner + glm::vec2(x + 1, z) * cellSize));
			}
		}
	}
	auto cross = [](glm::vec2 u, glm::vec2 v) { return u.x * v.y - u.y * v.x; };
	auto crosses = [&](glm::vec2 a, glm::vec2 b, glm::vec2 c, glm::vec2 d) {
		return (cross(b - a, c - a) > 0.0f) != (cross(b - a, d - a) > 0.0f) && (cross(d - c, a - c) > 0.0f) != (cross(d - c, b - c) > 0.0f);
	};

	Rng rng(11);
	int clear = 0, blocked = 0, wrong = 0;
	for (int i = 0; i < 4000; ++i) {
		// From a point in the origin chunk to one up to 30 m away (all of it in loaded chunks)
		const glm::vec2 a(chunkSize * rng.uniform(), chunkSize * rng.uniform());
		const float angle = 6.2831853f * rng.uniform(), length = 30.0f * rng.uniform();
		const glm::vec2 b = a + length * glm::vec2(std::cos(angle), std::sin(angle));
		bool hit = false;
		for (const auto &s : segments) hit = hit || crosses(a, b, s.first, s.second);
		const bool seen = maze.lineOfSight(a, b);
		if (seen == hit) ++wrong;
		(seen ? clear : blocked) += 1;
	}
	CHECK(wrong == 0);
	CHECK(clear > 200 && blocked > 200);
	std::cout << "Line of sight: " << clear << " clear and " << blocked << " blocked, " << wrong << " that disagree with the walls" << std::endl;
}

// Two walkable cells in a straight line `cells` apart, with a clear line of sight between their middles and no wall
// between them: a place for the monster and one for the player
static bool FindStraightRun(const Maze &maze, int cells, glm::ivec2 &a, glm::ivec2 &b) {
	for (int z = 0; z < chunkCells; ++z) {
		for (int x = 0; x < chunkCells; ++x) {
			for (const glm::ivec2 d : { glm::ivec2(1, 0), glm::ivec2(0, 1) }) {
				a = glm::ivec2(x, z);
				b = a + cells * d;
				if (!maze.walkable(a) || !maze.walkable(b) || Steps(maze, a, b) != cells) continue;
				if (maze.lineOfSight(Maze::Middle(a), Maze::Middle(b))) return true;
			}
		}
	}
	return false;
}

// Seeing the player down a corridor, it chases them at its running speed and strikes, and a player who stands still
// is caught; it never walks into a wall. With `shiftAt` >= 0, the origin moves by a chunk at that time, as it does when
// the player crosses into another chunk, and the chase goes on.
static void TestChase(const SkinnedModel &model, Chunks &chunks, const Maze &maze, float shiftAt) {
	glm::ivec2 a, b;
	CHECK(FindStraightRun(maze, 5, a, b));
	glm::vec2 player = Maze::Middle(b);
	const glm::vec2 start = Maze::Middle(a);
	const glm::vec2 toPlayer = player - start;

	Monster monster(model);
	monster.spawn(start, std::atan2(toPlayer.x, toPlayer.y), 3);
	float t = 0.0f, chaseAt = -1.0f, strikeAt = -1.0f;
	float chaseDistance = 0.0f;
	bool inWall = false, shifted = false;
	glm::vec2 last = monster.position();
	for (int i = 0; i < 20 * 60 && !monster.caught(); ++i) {
		monster.update(maze, player, Footsteps::Silent, dt);
		t += dt;
		if (monster.state() == Monster::State::Chase) chaseDistance += glm::length(monster.position() - last);
		last = monster.position();
		if (chaseAt < 0.0f && monster.state() == Monster::State::Chase) chaseAt = t;
		if (strikeAt < 0.0f && monster.state() == Monster::State::Strike) strikeAt = t;
		inWall = inWall || InWall(maze, monster.position());
		if (shiftAt >= 0.0f && !shifted && t >= shiftAt) {
			const glm::vec2 by(chunkSize, 0.0f);
			chunks.origin.x += 1;
			monster.shift(by);
			player -= by;
			last -= by;
			shifted = true;
		}
	}
	chunks.origin = glm::ivec2(0);
	CHECK(chaseAt >= 0.0f && chaseAt < 0.6f);
	CHECK(strikeAt > chaseAt);
	CHECK(monster.caught());
	CHECK(!inWall);
	const float speed = strikeAt > chaseAt ? chaseDistance / (strikeAt - chaseAt) : 0.0f;
	CHECK(speed > 2.3f && speed < 3.3f);
	CHECK(t - strikeAt > 0.4f);    // the strike takes the time of its clip
	std::cout << "Chase" << (shiftAt >= 0.0f ? " (the origin moving by a chunk at " + std::to_string(shiftAt) + " s)" : "") << ": seen at "
	          << chaseAt << " s, " << glm::length(toPlayer) << " m away; ran at " << speed << " m/s; struck at " << strikeAt
	          << " s; caught at " << t << " s" << std::endl;
}

// It hears a running player through open edges up to 10 cells away, but a walking one only up to 4: a player out of
// sight 7 cells' walk away is heard running, not walking, and it goes to look
static void TestHearing(const SkinnedModel &model, const Maze &maze) {
	// Two cells 7 steps apart with no line of sight between them
	glm::ivec2 a(-1), b(-1);
	bool found = false;
	for (int z = 0; z < chunkCells && !found; ++z) {
		for (int x = 0; x < chunkCells && !found; ++x) {
			a = glm::ivec2(x, z);
			std::vector<std::pair<glm::ivec2, int>> cells;
			maze.reach(a, 7, cells);
			for (const std::pair<glm::ivec2, int> &c : cells) {
				if (c.second == 7 && !maze.lineOfSight(Maze::Middle(a), Maze::Middle(c.first))) {
					b = c.first;
					found = true;
					break;
				}
			}
		}
	}
	CHECK(found);
	const glm::vec2 player = Maze::Middle(b);
	for (Footsteps footsteps : { Footsteps::Walking, Footsteps::Running }) {
		Monster monster(model);
		monster.spawn(Maze::Middle(a), 0.0f, 5);
		bool investigated = false;
		for (int i = 0; i < 30; ++i) {    // half a second: one look and listen
			monster.update(maze, player, footsteps, dt);
			investigated = investigated || monster.state() == Monster::State::Investigate;
		}
		CHECK(investigated == (footsteps == Footsteps::Running));
		if (footsteps == Footsteps::Running) {
			// It goes to where it heard them, along the maze
			for (int i = 0; i < 4 * 60; ++i) monster.update(maze, player, Footsteps::Silent, dt);
			const int nearer = Steps(maze, Maze::CellOf(monster.position()), b);
			CHECK(nearer >= 0 && nearer < 7);
			std::cout << "Hearing: a player 7 cells' walk away, out of sight, is heard running but not walking; 4 s later the Hollow is "
			          << nearer << " cells from them" << std::endl;
		}
	}
}

// Alone, it wanders: it keeps moving through the maze, never into a wall or a pool, and never stuck for long. Its feet
// come down about once for every metre or so it walks, each on the floor beside it (the footfalls its steps sound at).
static void TestWander(const SkinnedModel &model, const Maze &maze) {
	Monster monster(model);
	monster.spawn(Maze::Middle(glm::ivec2(8, 8)), 0.0f, 9);
	const glm::vec2 player(5000.0f, 5000.0f);    // far away, outside the loaded chunks
	float distance = 0.0f, worstWindow = 1e9f, window = 0.0f;
	bool inWall = false, offFloor = false;
	std::set<std::pair<int, int>> visited;
	glm::vec2 last = monster.position();
	int footfalls = monster.footfalls();
	float highestFootfall = 0.0f, widestFootfall = 0.0f;    // metres above the floor, and from the middle of its body
	for (int i = 1; i <= 180 * 60; ++i) {
		monster.update(maze, player, Footsteps::Silent, dt);
		if (monster.footfalls() != footfalls) {
			footfalls = monster.footfalls();
			const glm::vec3 foot = monster.lastFootfall();
			highestFootfall = std::max(highestFootfall, foot.y);
			widestFootfall = std::max(widestFootfall, glm::length(glm::vec2(foot.x, foot.z) - monster.position()));
		}
		const float step = glm::length(monster.position() - last);
		distance += step;
		window += step;
		if (i % (20 * 60) == 0) {
			worstWindow = std::min(worstWindow, window);
			window = 0.0f;
		}
		last = monster.position();
		inWall = inWall || InWall(maze, monster.position());
		offFloor = offFloor || !maze.walkable(Maze::CellOf(monster.position()));
		const glm::ivec2 c = Maze::CellOf(monster.position());
		visited.insert(std::make_pair(c.x, c.y));
	}
	CHECK(monster.state() == Monster::State::Wander);
	CHECK(distance > 50.0f);
	CHECK(worstWindow > 3.0f);
	CHECK(visited.size() > 15);
	CHECK(!inWall && !offFloor);
	CHECK(footfalls > 0.5f * distance && footfalls < 2.0f * distance);
	CHECK(highestFootfall < 0.25f && widestFootfall < 1.0f);
	std::cout << "Wander: " << distance << " m in 3 minutes, through " << visited.size() << " cells; at least " << worstWindow
	          << " m in every 20 s; " << footfalls << " footfalls, " << footfalls / distance << " a metre, at most "
	          << highestFootfall << " m above the floor and " << widestFootfall << " m from its middle" << std::endl;
}

// The director: an omen after 45 s, its reach growing, then the monster out of the player's sight 6 to 12 steps' walk
// away; and once the monster has caught the player, black, the player woken somewhere else once, and the picture back
static void TestDirector(const SkinnedModel &model, const Maze &maze) {
	Director director(13);
	Monster monster(model);
	const glm::vec2 player = Maze::Middle(glm::ivec2(8, 8)), forward(0.0f, -1.0f);
	float t = 0.0f, omenAt = -1.0f, huntAt = -1.0f, reachBefore = -1.0f;
	bool growing = true;
	while (t < 60.0f && director.phase() != Director::Phase::Hunt) {
		monster.update(maze, player, Footsteps::Silent, dt);
		director.update(maze, monster, player, forward, dt);
		t += dt;
		if (omenAt < 0.0f && director.phase() == Director::Phase::Omen) omenAt = t;
		if (director.phase() == Director::Phase::Omen) {
			growing = growing && director.eaterReach() >= reachBefore;
			reachBefore = director.eaterReach();
		}
	}
	huntAt = t;
	CHECK(std::fabs(omenAt - 45.0f) < 0.1f);
	CHECK(std::fabs(huntAt - omenAt - 4.0f) < 0.1f);
	CHECK(growing && director.eaterReach() > 7.0f);
	CHECK(monster.present());
	const int steps = Steps(maze, Maze::CellOf(player), Maze::CellOf(monster.position()));
	CHECK(steps >= 6 && steps <= 12);
	CHECK(!maze.lineOfSight(player, monster.position()));
	std::cout << "Director: an omen at " << omenAt << " s, the Hollow at " << huntAt << " s, " << steps << " steps' walk from the player, out of sight" << std::endl;

	// Caught: the monster right beside the player
	director.spawnNow(monster, player + glm::vec2(0.8f, 0.0f), -1.5707963f);
	int wakes = 0;
	float caughtAt = -1.0f, darkest = 1.0f, wokeAt = -1.0f;
	t = 0.0f;
	while (t < 15.0f && !(caughtAt >= 0.0f && director.phase() == Director::Phase::Quiet)) {
		monster.update(maze, player, Footsteps::Silent, dt);
		director.update(maze, monster, player, forward, dt);
		t += dt;
		if (caughtAt < 0.0f && director.phase() == Director::Phase::Caught) caughtAt = t;
		if (director.phase() == Director::Phase::Caught) darkest = std::min(darkest, director.brightness());
		if (director.wakeNow()) {
			++wakes;
			wokeAt = t;
		}
	}
	CHECK(caughtAt > 0.0f && caughtAt < 3.0f);
	CHECK(!monster.present());
	CHECK(darkest == 0.0f && director.brightness() == 1.0f);
	CHECK(wakes == 1 && wokeAt > caughtAt);
	CHECK(director.phase() == Director::Phase::Quiet && director.timeToNext() >= 59.0f && director.timeToNext() <= 120.0f);
	std::cout << "Caught at " << caughtAt << " s; woken elsewhere at " << wokeAt << " s; the picture back by " << t
	          << " s; the next omen in " << director.timeToNext() << " s" << std::endl;
}

// A mesh skinned on the CPU, as shaders/skinned.vert skins it
static std::vector<glm::vec3> Skin(const PlantMesh &mesh, const std::vector<glm::mat4> &skinning) {
	std::vector<glm::vec3> positions;
	for (const SkinnedVertex &v : mesh.vertices) {
		glm::mat4 skin(0.0f);
		for (int k = 0; k < 4; ++k) skin += v.weights[k] * skinning[v.joints[k]];
		positions.push_back(glm::vec3(skin * glm::vec4(v.position, 1.0f)));
	}
	return positions;
}

// A tendril reaches for targets all round below it, as the game has it reach, 8 sweeps of CCD a frame: never bending
// more than maxBend at a joint, its bones keeping their length; it gets its tip to within 1 cm of the targets that are
// plainly within its reach (0.8 m to 1 m from the root, and within 50 degrees of straight down: bent as it may be only
// 24 degrees at each of its 10 joints, it cannot curl its tip nearer than about 0.6 m, and between that and 0.8 m
// it only just can); and skinned, its mesh keeps every ring at least 95% as wide as it is hanging straight, so it
// bends without collapsing
static void TestTendril() {
	std::mt19937 random(7);
	std::uniform_real_distribution<float> unit(0.0f, 1.0f);
	const PlantMesh mesh = Tendril::MakeMesh();
	const int rings = Tendril::bones * Tendril::ringsPerBone;
	auto widths = [&](const std::vector<glm::vec3> &positions) {
		std::vector<float> w;
		for (int j = 0; j < rings; ++j) {
			glm::vec3 middle(0.0f);
			for (int a = 0; a < Tendril::sides; ++a) middle += positions[j * Tendril::sides + a] / (float)Tendril::sides;
			float width = 0.0f;
			for (int a = 0; a < Tendril::sides; ++a) width += glm::length(positions[j * Tendril::sides + a] - middle) / Tendril::sides;
			w.push_back(width);
		}
		return w;
	};
	Tendril tendril;
	const std::vector<float> straight = widths(Skin(mesh, tendril.skinning()));
	float worstBend = 0.0f, worstLength = 0.0f, narrowest = 1.0f, mostBent = 0.0f;
	int plain = 0, reached = 0;
	for (int i = 0; i < 800; ++i) {
		const float distance = 0.2f + 1.3f * unit(random), away = 1.4f * unit(random), around = 6.2831853f * unit(random);
		const glm::vec3 target = distance * glm::vec3(std::sin(away) * std::cos(around), -std::cos(away), std::sin(away) * std::sin(around));
		for (int frame = 0; frame < 30; ++frame) tendril.reach(target, 8);
		float bent = 0.0f;
		for (int b = 0; b < Tendril::bones; ++b) {
			const glm::vec3 above = b == 0 ? glm::vec3(0.0f, -1.0f, 0.0f) : tendril.direction(b - 1);
			const float bend = std::acos(glm::clamp(glm::dot(above, tendril.direction(b)), -1.0f, 1.0f));
			worstBend = std::max(worstBend, bend);
			bent += bend;
			worstLength = std::max(worstLength, std::fabs(glm::length(tendril.joint(b + 1) - tendril.joint(b)) - Tendril::boneLength));
		}
		mostBent = std::max(mostBent, bent);
		if (distance >= 0.8f && distance <= 1.0f && away <= 0.87f) {
			++plain;
			if (glm::length(tendril.joint(Tendril::bones) - target) < 0.01f) ++reached;
		}
		const std::vector<float> w = widths(Skin(mesh, tendril.skinning()));
		for (int j = 0; j < rings; ++j) narrowest = std::min(narrowest, w[j] / straight[j]);
	}
	std::cout << "Tendril: the sharpest bend at a joint " << glm::degrees(worstBend) << " degrees (at most "
	          << glm::degrees(Tendril::maxBend) << "), " << glm::degrees(mostBent) << " in all along the chain; bones "
	          << worstLength * 1000.0f << " mm off their length at worst; " << reached << " of " << plain
	          << " targets plainly within reach reached; the narrowest ring " << 100.0f * narrowest << "% of its width" << std::endl;
	CHECK(worstBend <= Tendril::maxBend + 1e-3f);
	CHECK(worstLength < 1e-4f);
	CHECK(plain > 50 && reached == plain);
	CHECK(narrowest >= 0.95f);
}

// A watcher bloom turns its eye to whoever it watches, wherever round it they stand: within 4 s its gaze points at them
// to within 2 degrees, though in the first 0.1 s it turns no faster than turnRate. When it stops watching it hangs its
// head.
static void TestWatcherBloom() {
	std::mt19937 random(3);
	std::uniform_real_distribution<float> unit(0.0f, 1.0f);
	const float dt = 1.0f / 60.0f;
	float worst = 0.0f, fastest = 0.0f;
	for (int i = 0; i < 100; ++i) {
		WatcherBloom bloom(6.2831853f * unit(random));
		const float around = 6.2831853f * unit(random), distance = 1.5f + 6.5f * unit(random);
		const glm::vec3 target(distance * std::sin(around), 1.2f + 0.7f * unit(random), distance * std::cos(around));
		glm::vec3 gaze = bloom.gaze();
		for (int frame = 0; frame < 240; ++frame) {
			bloom.update(target, true, frame * dt, dt);
			if (frame == 5) {
				const glm::vec2 before = glm::normalize(glm::vec2(gaze.x, gaze.z)), after = glm::normalize(glm::vec2(bloom.gaze().x, bloom.gaze().z));
				fastest = std::max(fastest, std::acos(glm::clamp(glm::dot(before, after), -1.0f, 1.0f)) / (6 * dt));
			}
		}
		worst = std::max(worst, std::acos(glm::clamp(glm::dot(bloom.gaze(), glm::normalize(target - bloom.eye())), -1.0f, 1.0f)));
		gaze = bloom.gaze();
		for (int frame = 0; frame < 240; ++frame) bloom.update(target, false, 4.0f + frame * dt, dt);
		CHECK(bloom.gaze().y < -0.5f);
	}
	std::cout << "Watcher bloom: its gaze within " << glm::degrees(worst) << " degrees of the watched after 4 s; turning at most "
	          << fastest << " radians a second about the vertical" << std::endl;
	CHECK(worst < glm::radians(2.0f));
	CHECK(fastest <= WatcherBloom::turnRate * 1.01f);
}

// Moths round the lights near the spawn: over a minute every swarm stays round its light, no moth more than 0.8 m from
// the middle of its swarm's flight (found from a first run, as the moths are the same every run); that middle is just
// under the panel; no moth goes into the ceiling; and they keep flying, on average at least at their least speed and
// never faster than their most
static void TestMoths(const Maze &maze) {
	const glm::vec3 eye(20.0f, 1.6f, 20.0f);
	const float dt = 1.0f / 60.0f;
	const int frames = 3600;
	auto run = [&](const std::function<void(const std::vector<Moths::Instance> &before, const std::vector<Moths::Instance> &now)> &visit) {
		Moths moths(Mix64(1));
		moths.update(maze, eye, dt);
		for (int frame = 1; frame <= frames; ++frame) {
			const std::vector<Moths::Instance> before = moths.instances();
			moths.update(maze, eye, dt);
			visit(before, moths.instances());
		}
	};
	std::vector<glm::vec3> middles;
	bool steady = true;
	run([&](const std::vector<Moths::Instance> &before, const std::vector<Moths::Instance> &now) {
		if (now.size() != before.size() || now.size() % Moths::perSwarm != 0) steady = false;
		middles.resize(now.size() / Moths::perSwarm, glm::vec3(0.0f));
		for (size_t k = 0; k < now.size(); ++k) middles[k / Moths::perSwarm] += glm::vec3(now[k].place) / (float)(frames * Moths::perSwarm);
	});
	float widest = 0.0f, highest = 0.0f, lowest = ceilingHeight, fastest = 0.0f, travelled = 0.0f;
	run([&](const std::vector<Moths::Instance> &before, const std::vector<Moths::Instance> &now) {
		for (size_t k = 0; k < now.size() && k < before.size(); ++k) {
			const glm::vec3 p(now[k].place);
			widest = std::max(widest, glm::length(p - middles[k / Moths::perSwarm]));
			highest = std::max(highest, p.y);
			const float step = glm::length(p - glm::vec3(before[k].place));
			fastest = std::max(fastest, step / dt);
			travelled += step;
			if (!std::isfinite(p.x + p.y + p.z)) steady = false;
		}
	});
	for (const glm::vec3 &m : middles) lowest = std::min(lowest, m.y);
	const float average = travelled / (frames * dt * middles.size() * Moths::perSwarm);
	std::cout << "Moths: " << middles.size() * Moths::perSwarm << " in " << middles.size() << " swarms; over a minute, none more than "
	          << widest << " m from the middle of its swarm's flight, the lowest middle at " << lowest << " m; the highest moth at "
	          << highest << " m (the ceiling at " << ceilingHeight << "); flying " << average << " m/s on average, at most "
	          << fastest << std::endl;
	CHECK(!middles.empty() && steady);
	CHECK(widest < 0.8f);
	CHECK(lowest > ceilingHeight - 0.6f);
	CHECK(highest < ceilingHeight - 0.02f);
	CHECK(average >= Moths::minSpeed && fastest <= Moths::maxSpeed + 1e-3f);
}

int main() {
	SkinnedModel model;
	std::string error;
	if (!LoadSkinnedModel(PROJECT_DIR "/assets/models/monster.glb", model, error)) {
		std::cerr << "Could not load the monster's model: " << error << std::endl;
		return 1;
	}
	Chunks chunks(1, 2);
	const Maze maze([&](glm::ivec2 chunk) { return chunks.at(chunk); });

	TestPaths(maze);
	TestReach(maze);
	TestLineOfSight(maze, chunks);
	TestChase(model, chunks, maze, -1.0f);
	TestChase(model, chunks, maze, 0.5f);
	TestHearing(model, maze);
	TestWander(model, maze);
	TestDirector(model, maze);
	TestTendril();
	TestWatcherBloom();
	TestMoths(maze);

	if (failures > 0) {
		std::cerr << failures << " check(s) failed" << std::endl;
		return 1;
	}
	std::cout << "All creature tests passed" << std::endl;
	return 0;
}
