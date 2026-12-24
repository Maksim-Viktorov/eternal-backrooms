#include <world/chunk.h>
#include <world/hash.h>
#include <world/props.h>
#include <world/showcase.h>

#include <algorithm>
#include <cmath>

const char *ZoneName(Zone zone) {
	switch (zone) {
	case Zone::YellowRooms: return "Yellow Rooms";
	case Zone::PillarHall: return "Pillar Hall";
	case Zone::Overgrowth: return "Overgrowth";
	case Zone::DarkSector: return "Dark Sector";
	case Zone::FloodedTiles: return "Flooded Tiles";
	}
	return "?";
}

Zone ZoneAt(uint64_t seed, ChunkCoord c) {
	// The showcase level, while the flythrough plays, has the zones it was drawn with
	const Showcase *showcase = ShowcaseInUse();
	if (showcase != NULL && Showcase::contains(c)) return showcase->layout(c).zone;

	// The spawn chunk is always in the Yellow Rooms, around the showcase room
	if (c.x == 0 && c.z == 0) return Zone::YellowRooms;

	// Three independent noise fields, so that zones meet each other in any order
	float water = ValueNoise(seed, c.x, c.z, 5, Purpose::ZoneWater);
	float darkness = ValueNoise(seed, c.x, c.z, 4, Purpose::ZoneDarkness);
	float growth = ValueNoise(seed, c.x, c.z, 3, Purpose::ZoneGrowth);
	if (water > 0.80f) return Zone::FloodedTiles;
	if (darkness > 0.70f) return Zone::DarkSector;
	if (growth > 0.68f) return Zone::Overgrowth;
	if (growth < 0.30f) return Zone::PillarHall;
	return Zone::YellowRooms;
}

// The doorways of one chunk border (open[i] is true where cell i along it has no wall).
// They come from the border's own hash, so the chunks on both sides build the same wall.
static void Doorways(uint64_t seed, ChunkCoord low, ChunkCoord high, Purpose purpose, bool open[chunkCells]) {
	// Between two pillar halls there is no wall at all, so the hall goes on across the border
	bool hall = ZoneAt(seed, low) == Zone::PillarHall && ZoneAt(seed, high) == Zone::PillarHall;
	for (int i = 0; i < chunkCells; ++i) open[i] = hall;
	if (hall) return;

	// Otherwise two to four doorways, each one cell wide, never side by side, and never in the first or last cell.
	// So every post on the border has a border wall beside it, and the chunk's corners always have walls.
	Rng rng(Hash(seed, high.x, high.z, purpose));
	std::vector<int> candidates;
	for (int i = 1; i < chunkCells - 1; ++i) candidates.push_back(i);
	int doorways = 2 + rng.below(3);
	for (int d = 0; d < doorways && !candidates.empty(); ++d) {
		int i = candidates[rng.below((int)candidates.size())];
		open[i] = true;
		candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
			[i](int c) { return c >= i - 1 && c <= i + 1; }), candidates.end());
	}
}

// The border at x = x * 40 m, between chunks (x - 1, z) and (x, z). Its cells run along z.
// A border of the showcase level's chunks, while the flythrough plays, is as the level has it, on both sides.
static void BorderX(uint64_t seed, int64_t x, int64_t z, bool open[chunkCells]) {
	const Showcase *showcase = ShowcaseInUse();
	if (showcase != NULL && (Showcase::contains(ChunkCoord{ x - 1, z }) || Showcase::contains(ChunkCoord{ x, z }))) showcase->borderX(x, z, open);
	else Doorways(seed, ChunkCoord{ x - 1, z }, ChunkCoord{ x, z }, Purpose::BorderX, open);
}

// The border at z = z * 40 m, between chunks (x, z - 1) and (x, z). Its cells run along x.
static void BorderZ(uint64_t seed, int64_t x, int64_t z, bool open[chunkCells]) {
	const Showcase *showcase = ShowcaseInUse();
	if (showcase != NULL && (Showcase::contains(ChunkCoord{ x, z - 1 }) || Showcase::contains(ChunkCoord{ x, z }))) showcase->borderZ(x, z, open);
	else Doorways(seed, ChunkCoord{ x, z - 1 }, ChunkCoord{ x, z }, Purpose::BorderZ, open);
}

// How rooms are cut in each zone, counted in cells
struct RoomRules {
	int maxRoom;            // rooms are at most this long on each side (corridors can be longer)
	float stopChance;       // the chance that a region of room size is not divided any further
	float corridorChance;   // the chance that a split cuts off a corridor one cell wide
	float loopChance;       // the chance that a wall edge is taken out afterwards, to make loops
};

static RoomRules RulesFor(Zone zone) {
	switch (zone) {
	case Zone::DarkSector:   return { 3, 0.4f, 0.35f, 0.06f };    // tight and maze-like
	case Zone::Overgrowth:   return { 7, 0.5f, 0.10f, 0.15f };    // big rooms, room for plants
	case Zone::FloodedTiles: return { 8, 0.6f, 0.10f, 0.12f };    // halls
	default:                 return { 5, 0.5f, 0.20f, 0.10f };
	}
}

struct CellRect {
	int x0, z0, x1, z1;    // cells [x0, x1) x [z0, z1)
};

// A wall along z at x = at, from z0 to z1, with one or two doorways
static void AddWallX(ChunkLayout &layout, Rng &rng, int at, int z0, int z1) {
	for (int z = z0; z < z1; ++z) layout.wallX[z][at] = true;
	int doorways = (z1 - z0 >= 4 && rng.chance(0.5f)) ? 2 : 1;
	for (int d = 0; d < doorways; ++d) layout.wallX[z0 + rng.below(z1 - z0)][at] = false;
}

// A wall along x at z = at, from x0 to x1, with one or two doorways
static void AddWallZ(ChunkLayout &layout, Rng &rng, int at, int x0, int x1) {
	for (int x = x0; x < x1; ++x) layout.wallZ[at][x] = true;
	int doorways = (x1 - x0 >= 4 && rng.chance(0.5f)) ? 2 : 1;
	for (int d = 0; d < doorways; ++d) layout.wallZ[at][x0 + rng.below(x1 - x0)] = false;
}

// Recursive division (Buck 2015): split the region with a wall that has a doorway, then split both sides again,
// until the pieces are room-sized. Each wall keeps a doorway, so the two sides always stay connected.
static void Divide(ChunkLayout &layout, Rng &rng, const RoomRules &rules, CellRect r, std::vector<CellRect> &rooms) {
	int w = r.x1 - r.x0, h = r.z1 - r.z0;
	bool corridor = w == 1 || h == 1;    // a corridor one cell wide stays whole, however long it is
	bool roomSized = w <= rules.maxRoom && h <= rules.maxRoom;
	if (corridor || (roomSized && rng.chance(rules.stopChance))) {
		rooms.push_back(r);
		return;
	}

	// Split across the longer side, either way if the region is square
	bool wallAlongZ = w > h || (w == h && rng.chance(0.5f));
	int length = wallAlongZ ? w : h;
	int at;    // cells on the low side of the new wall
	if (length >= 3 && rng.chance(rules.corridorChance)) at = rng.chance(0.5f) ? 1 : length - 1;
	else at = 1 + rng.below(length - 1);

	if (wallAlongZ) {
		AddWallX(layout, rng, r.x0 + at, r.z0, r.z1);
		Divide(layout, rng, rules, { r.x0, r.z0, r.x0 + at, r.z1 }, rooms);
		Divide(layout, rng, rules, { r.x0 + at, r.z0, r.x1, r.z1 }, rooms);
	} else {
		AddWallZ(layout, rng, r.z0 + at, r.x0, r.x1);
		Divide(layout, rng, rules, { r.x0, r.z0, r.x1, r.z0 + at }, rooms);
		Divide(layout, rng, rules, { r.x0, r.z0 + at, r.x1, r.z1 }, rooms);
	}
}

static Light PanelState(Rng &rng, Zone zone) {
	float r = rng.uniform();
	if (zone == Zone::DarkSector) return r < 0.12f ? Light::On : (r < 0.30f ? Light::Flickering : Light::Off);
	return r < 0.86f ? Light::On : (r < 0.93f ? Light::Flickering : Light::Off);
}

// The posts at a chunk's corners: a post stands where any of the four edges meeting there has a wall.
// Two of those edges belong to the borders of neighbouring chunks, so their borders are worked out too.
static void CornerPosts(uint64_t seed, ChunkLayout &layout) {
	const int n = chunkCells;
	const ChunkCoord coord = layout.coord;
	bool a[chunkCells], b[chunkCells];
	BorderX(seed, coord.x, coord.z - 1, a);        // low x, low z
	BorderZ(seed, coord.x - 1, coord.z, b);
	layout.cornerPost[0][0] = layout.wallX[0][0] || layout.wallZ[0][0] || !a[n - 1] || !b[n - 1];
	BorderX(seed, coord.x + 1, coord.z - 1, a);    // high x, low z
	BorderZ(seed, coord.x + 1, coord.z, b);
	layout.cornerPost[0][1] = layout.wallX[0][n] || layout.wallZ[0][n - 1] || !a[n - 1] || !b[0];
	BorderX(seed, coord.x, coord.z + 1, a);        // low x, high z
	BorderZ(seed, coord.x - 1, coord.z + 1, b);
	layout.cornerPost[1][0] = layout.wallX[n - 1][0] || layout.wallZ[n][0] || !a[0] || !b[n - 1];
	BorderX(seed, coord.x + 1, coord.z + 1, a);    // high x, high z
	BorderZ(seed, coord.x + 1, coord.z + 1, b);
	layout.cornerPost[1][1] = layout.wallX[n - 1][n] || layout.wallZ[n][n - 1] || !a[0] || !b[0];
}

ChunkLayout GenerateChunk(uint64_t seed, ChunkCoord coord) {
	// The showcase level's chunks, while the flythrough plays, are drawn, not generated: only their corner posts are
	// worked out, as for any chunk, since they depend on the borders of the chunks round them
	const Showcase *showcase = ShowcaseInUse();
	if (showcase != NULL && Showcase::contains(coord)) {
		ChunkLayout layout = showcase->layout(coord);
		CornerPosts(seed, layout);
		return layout;
	}

	ChunkLayout layout;
	layout.coord = coord;
	layout.zone = ZoneAt(seed, coord);
	const int n = chunkCells;

	// 1. The four borders, shared with the neighbours
	bool open[chunkCells];
	BorderX(seed, coord.x, coord.z, open);
	for (int i = 0; i < n; ++i) layout.wallX[i][0] = !open[i];
	BorderX(seed, coord.x + 1, coord.z, open);
	for (int i = 0; i < n; ++i) layout.wallX[i][n] = !open[i];
	BorderZ(seed, coord.x, coord.z, open);
	for (int i = 0; i < n; ++i) layout.wallZ[0][i] = !open[i];
	BorderZ(seed, coord.x, coord.z + 1, open);
	for (int i = 0; i < n; ++i) layout.wallZ[n][i] = !open[i];

	// 2. The inside: pillars in a pillar hall, rooms everywhere else
	std::vector<CellRect> rooms;
	bool spawn = coord.x == 0 && coord.z == 0;
	if (layout.zone == Zone::PillarHall) {
		// Pillars at every second cell corner, 5 m apart. The odd corners are never on a border,
		// and the pattern carries on evenly into a neighbouring hall.
		Rng rng(Hash(seed, coord.x, coord.z, Purpose::Pillars));
		for (int z = 1; z < n; z += 2) {
			for (int x = 1; x < n; x += 2) {
				if (rng.chance(0.92f)) layout.pillars.push_back(glm::ivec2(x, z));
			}
		}
		rooms.push_back({ 0, 0, n, n });
	} else {
		Rng rng(Hash(seed, coord.x, coord.z, Purpose::Rooms));
		RoomRules rules = RulesFor(layout.zone);
		if (spawn) {
			// Two fixed walls cut off the showcase room in the corner, then the rest is divided as usual
			const int s = showcaseCells;
			AddWallX(layout, rng, s, 0, n);
			AddWallZ(layout, rng, s, 0, s);
			rooms.push_back({ 0, 0, s, s });
			Divide(layout, rng, rules, { 0, s, s, n }, rooms);
			Divide(layout, rng, rules, { s, 0, n, n }, rooms);
		} else {
			Divide(layout, rng, rules, { 0, 0, n, n }, rooms);
		}

		// 3. Take out a few inside walls, so that there are loops: the Backrooms should not feel like a tree.
		// The showcase room keeps its walls.
		Rng loops(Hash(seed, coord.x, coord.z, Purpose::Loops));
		for (int z = 0; z < n; ++z) {
			for (int x = 1; x < n; ++x) {
				bool showcase = spawn && x == showcaseCells && z < showcaseCells;
				if (layout.wallX[z][x] && !showcase && loops.chance(rules.loopChance)) layout.wallX[z][x] = false;
			}
		}
		for (int z = 1; z < n; ++z) {
			for (int x = 0; x < n; ++x) {
				bool showcase = spawn && z == showcaseCells && x < showcaseCells;
				if (layout.wallZ[z][x] && !showcase && loops.chance(rules.loopChance)) layout.wallZ[z][x] = false;
			}
		}
	}

	// A mirror corridor, now and then in the Yellow Rooms: one long side of a corridor is a mirror, wherever it has
	// a wall. The showcase room always has a mirror on its west wall.
	if (spawn) {
		for (int z = 0; z < showcaseCells; ++z) {
			if (layout.wallX[z][0]) layout.mirrorX[z][0] |= 2;
		}
	} else if (layout.zone == Zone::YellowRooms) {
		Rng mirrors(Hash(seed, coord.x, coord.z, Purpose::Mirrors));
		const CellRect *longest = NULL;
		for (const CellRect &r : rooms) {
			int length = std::max(r.x1 - r.x0, r.z1 - r.z0);
			bool corridor = r.x1 - r.x0 == 1 || r.z1 - r.z0 == 1;
			if (corridor && length >= 4 && (longest == NULL || length > std::max(longest->x1 - longest->x0, longest->z1 - longest->z0))) longest = &r;
		}
		if (longest != NULL && mirrors.chance(0.2f)) {
			const CellRect &r = *longest;
			bool lowSide = mirrors.chance(0.5f);
			if (r.z1 - r.z0 == 1) {
				// Along x: the wall on its north side (z0), whose face towards +z looks in, or on its south side (z1)
				for (int x = r.x0; x < r.x1; ++x) {
					if (lowSide && layout.wallZ[r.z0][x]) layout.mirrorZ[r.z0][x] |= 2;
					if (!lowSide && layout.wallZ[r.z1][x]) layout.mirrorZ[r.z1][x] |= 1;
				}
			} else {
				for (int z = r.z0; z < r.z1; ++z) {
					if (lowSide && layout.wallX[z][r.x0]) layout.mirrorX[z][r.x0] |= 2;
					if (!lowSide && layout.wallX[z][r.x1]) layout.mirrorX[z][r.x1] |= 1;
				}
			}
		}
	}

	// Wet patches on the carpet: the showcase room always has one, in the middle of the floor
	if (spawn) {
		layout.puddles.push_back(Puddle{ glm::ivec2(2, 2), glm::vec2(2.5f * cellSize), glm::vec2(0.95f, 0.7f), 0.5f });
	} else if (layout.zone == Zone::YellowRooms || layout.zone == Zone::Overgrowth || layout.zone == Zone::PillarHall) {
		Rng puddles(Hash(seed, coord.x, coord.z, Purpose::Puddles));
		const float chance = layout.zone == Zone::Overgrowth ? 0.10f : 0.05f;
		for (int z = 0; z < n; ++z) {
			for (int x = 0; x < n; ++x) {
				if (!puddles.chance(chance)) continue;
				Puddle p;
				p.cell = glm::ivec2(x, z);
				p.halfSize = glm::vec2(0.35f + 0.45f * puddles.uniform(), 0.35f + 0.45f * puddles.uniform());
				p.angle = 3.14159265f * puddles.uniform();
				// The wet part reaches at most 0.97 of the larger half size from the centre; it stays clear of the walls
				float room = 0.5f * cellSize - 0.5f * wallThickness - 0.97f * std::max(p.halfSize.x, p.halfSize.y);
				glm::vec2 offset = room * (2.0f * glm::vec2(puddles.uniform(), puddles.uniform()) - 1.0f);
				p.centre = (glm::vec2(x, z) + 0.5f) * cellSize + offset;
				layout.puddles.push_back(p);
			}
		}
	}

	// Pools: most rooms of the Flooded Tiles that are at least 3 x 3 cells have one, filling all but their outer ring
	if (layout.zone == Zone::FloodedTiles) {
		Rng pools(Hash(seed, coord.x, coord.z, Purpose::Pools));
		for (const CellRect &r : rooms) {
			if (r.x1 - r.x0 >= 3 && r.z1 - r.z0 >= 3 && pools.chance(0.75f)) {
				layout.pools.push_back(glm::ivec4(r.x0 + 1, r.z0 + 1, r.x1 - 1, r.z1 - 1));
			}
		}
	}

	// Glass lilies: one in the showcase room, standing by its puddle, and some in the cells of the Overgrowth,
	// each near a random corner of its cell
	if (spawn) {
		layout.props.push_back(Prop{ PropKind::GlassLily, glm::vec2(5.55f, 5.5f) });
	} else if (layout.zone == Zone::Overgrowth) {
		Rng props(Hash(seed, coord.x, coord.z, Purpose::Props));
		for (int z = 0; z < n; ++z) {
			for (int x = 0; x < n; ++x) {
				if (!props.chance(0.06f)) continue;
				glm::vec2 corner(props.chance(0.5f) ? 1.0f : -1.0f, props.chance(0.5f) ? 1.0f : -1.0f);
				glm::vec2 offset = corner * (0.7f + 0.1f * glm::vec2(props.uniform(), props.uniform()));
				layout.props.push_back(Prop{ PropKind::GlassLily, (glm::vec2(x, z) + 0.5f) * cellSize + offset });
			}
		}
	}

	// Things left in the rooms, which ones and how many by zone: office furniture in the Yellow Rooms, glowcaps,
	// tendrils and watcher blooms in the Overgrowth, a vending machine still lit in the Dark Sector, wet floor signs by
	// the pools of the Flooded Tiles.
	// At most one in a cell, and none in the showcase room or in a pool. A desk, a filing cabinet, a water cooler or a
	// vending machine stands with its back to one of its cell's walls; anything else stands in a corner of its cell,
	// turned any way. Either way it keeps clear of the walls, posts, pillars, pools and lilies, and of the lines
	// through the middle of the cells, along which the Hollow walks (src/creatures/monster.h): by its radius, 0.35 m,
	// and 5 cm more.
	{
		struct Choice {
			PropKind kind;
			int weight;
		};
		static const std::vector<Choice> yellowRooms = { { PropKind::OfficeChair, 3 }, { PropKind::Desk, 2 }, { PropKind::FilingCabinet, 2 },
			{ PropKind::CardboardBoxes, 3 }, { PropKind::WaterCooler, 1 }, { PropKind::VendingMachine, 1 }, { PropKind::CrtTelevision, 1 },
			{ PropKind::TrafficCone, 1 }, { PropKind::WetFloorSign, 1 }, { PropKind::MopBucket, 1 } };
		static const std::vector<Choice> pillarHall = { { PropKind::OfficeChair, 3 }, { PropKind::CardboardBoxes, 2 }, { PropKind::TrafficCone, 2 },
			{ PropKind::CrtTelevision, 1 } };
		static const std::vector<Choice> overgrowth = { { PropKind::Glowcaps, 4 }, { PropKind::Tendril, 3 }, { PropKind::WatcherBloom, 3 },
			{ PropKind::OfficeChair, 1 }, { PropKind::CardboardBoxes, 1 } };
		static const std::vector<Choice> darkSector = { { PropKind::VendingMachine, 2 }, { PropKind::CrtTelevision, 2 }, { PropKind::Glowcaps, 1 },
			{ PropKind::Tendril, 1 }, { PropKind::OfficeChair, 1 }, { PropKind::CardboardBoxes, 1 }, { PropKind::FilingCabinet, 1 } };
		static const std::vector<Choice> floodedTiles = { { PropKind::WetFloorSign, 3 }, { PropKind::MopBucket, 3 }, { PropKind::TrafficCone, 2 } };
		const std::vector<Choice> *choices = &yellowRooms;
		float chance = 0.08f;    // of a prop in a cell
		switch (layout.zone) {
		case Zone::YellowRooms: break;
		case Zone::PillarHall: choices = &pillarHall, chance = 0.05f; break;
		case Zone::Overgrowth: choices = &overgrowth, chance = 0.16f; break;
		case Zone::DarkSector: choices = &darkSector, chance = 0.06f; break;
		case Zone::FloodedTiles: choices = &floodedTiles, chance = 0.06f; break;
		}
		int total = 0;
		for (const Choice &c : *choices) total += c.weight;
		std::vector<Rect> taken = ChunkWalls(layout);
		auto overlaps = [&](const Rect &r) {
			for (const Rect &t : taken) {
				if (r.min.x < t.max.x - 0.01f && t.min.x < r.max.x - 0.01f && r.min.y < t.max.y - 0.01f && t.min.y < r.max.y - 0.01f) return true;
			}
			return false;
		};
		const float clear = 0.4f, face = 0.5f * cellSize - 0.5f * wallThickness;    // from the cell's middle lines; to a wall's face
		Rng furniture(Hash(seed, coord.x, coord.z, Purpose::Furniture));
		for (int z = 0; z < n; ++z) {
			for (int x = 0; x < n; ++x) {
				if (!furniture.chance(chance)) continue;
				int pick = furniture.below(total);
				PropKind kind = choices->front().kind;
				for (const Choice &c : *choices) {
					if (pick < c.weight) {
						kind = c.kind;
						break;
					}
					pick -= c.weight;
				}
				if ((spawn && x < showcaseCells && z < showcaseCells) || PoolAt(layout, x, z)) continue;
				const glm::vec2 middle = (glm::vec2(x, z) + 0.5f) * cellSize;
				const Rect f = PropFootprint(kind);
				Prop prop{ kind, middle, 0.0f };
				if (StandsAgainstWall(kind)) {
					// Its back 1 cm from a wall's face, facing into the cell, slid along the wall as far as it fits
					const bool walls[4] = { layout.wallX[z][x], layout.wallX[z][x + 1], layout.wallZ[z][x], layout.wallZ[z + 1][x] };
					const glm::vec2 inwards[4] = { glm::vec2(1, 0), glm::vec2(-1, 0), glm::vec2(0, 1), glm::vec2(0, -1) };
					const int first = furniture.below(4);
					int side = -1;
					for (int k = 0; k < 4 && side < 0; ++k) {
						if (walls[(first + k) % 4]) side = (first + k) % 4;
					}
					if (side < 0) continue;
					const glm::vec2 in = inwards[side], along(in.y, -in.x);    // along: the prop's own +x
					const float room = face - std::max(-f.min.x, f.max.x) - 0.05f;
					prop.yaw = std::atan2(in.x, in.y);
					prop.position = middle - in * (face - 0.01f + f.min.y) + along * (room > 0.0f ? room * (2.0f * furniture.uniform() - 1.0f) : 0.0f);
				} else {
					// In a corner of the cell, turned any way, or square to the walls if that way it does not fit
					const glm::vec2 corner(furniture.chance(0.5f) ? 1.0f : -1.0f, furniture.chance(0.5f) ? 1.0f : -1.0f);
					const float yaw = 6.2831853f * furniture.uniform();
					bool fits = false;
					for (float tryYaw : { yaw, 1.5707963f * std::round(yaw / 1.5707963f) }) {
						const Rect b = PropBounds(Prop{ kind, glm::vec2(0.0f), tryYaw });    // round where it stands
						glm::vec2 lo, hi;    // where it can stand, from the middle of the cell
						for (int a = 0; a < 2; ++a) {
							lo[a] = corner[a] > 0.0f ? clear - b.min[a] : -(face - 0.02f) - b.min[a];
							hi[a] = corner[a] > 0.0f ? face - 0.02f - b.max[a] : -clear - b.max[a];
						}
						if (lo.x > hi.x || lo.y > hi.y) continue;
						prop.yaw = tryYaw;
						prop.position = middle + lo + (hi - lo) * glm::vec2(furniture.uniform(), furniture.uniform());
						fits = true;
						break;
					}
					if (!fits) continue;
				}
				const Rect bounds = PropBounds(prop);
				if (overlaps(bounds)) continue;
				layout.props.push_back(prop);
				taken.push_back(bounds);
			}
		}
	}

	// 4. Ceiling panels: one in every cell, or in every second cell of a large room
	Rng lights(Hash(seed, coord.x, coord.z, Purpose::Lights));
	for (const CellRect &r : rooms) {
		bool large = (r.x1 - r.x0) * (r.z1 - r.z0) >= 12;
		for (int z = r.z0; z < r.z1; ++z) {
			for (int x = r.x0; x < r.x1; ++x) {
				if (large && (x + z) % 2 != 0) continue;
				layout.light[z][x] = PanelState(lights, layout.zone);
				layout.flicker[z][x] = (uint8_t)lights.below(256);
			}
		}
	}
	if (spawn) {
		// The showcase room's panels always work
		for (int z = 0; z < showcaseCells; ++z) {
			for (int x = 0; x < showcaseCells; ++x) {
				if (layout.light[z][x] != Light::None) layout.light[z][x] = Light::On;
			}
		}
	}

	// 5. The posts at the chunk's corners
	CornerPosts(seed, layout);
	return layout;
}

bool PoolAt(const ChunkLayout &layout, int x, int z) {
	for (const glm::ivec4 &p : layout.pools) {
		if (x >= p.x && z >= p.y && x < p.z && z < p.w) return true;
	}
	return false;
}

glm::ivec2 NearestDryCell(const ChunkLayout &layout, glm::ivec2 cell) {
	// Look in squares of growing size around the cell
	for (int reach = 0; reach < chunkCells; ++reach) {
		for (int dz = -reach; dz <= reach; ++dz) {
			for (int dx = -reach; dx <= reach; ++dx) {
				glm::ivec2 c = cell + glm::ivec2(dx, dz);
				if (std::max(std::abs(dx), std::abs(dz)) != reach || c.x < 0 || c.y < 0 || c.x >= chunkCells || c.y >= chunkCells) continue;
				if (!PoolAt(layout, c.x, c.y)) return c;
			}
		}
	}
	return cell;
}

bool PostAt(const ChunkLayout &layout, int x, int z) {
	const int n = chunkCells;
	bool cornerX = x == 0 || x == n, cornerZ = z == 0 || z == n;
	if (cornerX && cornerZ) return layout.cornerPost[z == n ? 1 : 0][x == n ? 1 : 0];

	// Any wall edge of this chunk that ends here. On a border, the neighbour's edge that ends here is not known,
	// but it does not matter: a border wall always has a wall edge on at least one side of each of its posts,
	// and an open border lies between two pillar halls, which have no walls inside.
	if (z > 0 && layout.wallX[z - 1][x]) return true;
	if (z < n && layout.wallX[z][x]) return true;
	if (x > 0 && layout.wallZ[z][x - 1]) return true;
	if (x < n && layout.wallZ[z][x]) return true;
	return false;
}

// A rectangle cut to the chunk, so that each chunk only covers its own ground
static Rect ClipToChunk(Rect r) {
	r.min = glm::max(r.min, glm::vec2(0.0f));
	r.max = glm::min(r.max, glm::vec2(chunkSize));
	return r;
}

std::vector<Rect> ChunkWalls(const ChunkLayout &layout) {
	const int n = chunkCells;
	const float t = wallThickness / 2.0f;
	std::vector<Rect> rects;

	// Each straight run of wall edges is one rectangle. It reaches half a wall thickness past the run's
	// two ends, so it also covers the posts there and the posts in between.
	for (int x = 0; x <= n; ++x) {
		for (int z = 0; z < n;) {
			if (!layout.wallX[z][x]) { ++z; continue; }
			int end = z;
			while (end < n && layout.wallX[end][x]) ++end;
			rects.push_back(ClipToChunk({ { x * cellSize - t, z * cellSize - t }, { x * cellSize + t, end * cellSize + t } }));
			z = end;
		}
	}
	for (int z = 0; z <= n; ++z) {
		for (int x = 0; x < n;) {
			if (!layout.wallZ[z][x]) { ++x; continue; }
			int end = x;
			while (end < n && layout.wallZ[z][end]) ++end;
			rects.push_back(ClipToChunk({ { x * cellSize - t, z * cellSize - t }, { end * cellSize + t, z * cellSize + t } }));
			x = end;
		}
	}

	// A corner post can stand only because of walls in the neighbouring chunks, so it gets its own (clipped) square
	for (int cz = 0; cz < 2; ++cz) {
		for (int cx = 0; cx < 2; ++cx) {
			if (!layout.cornerPost[cz][cx]) continue;
			glm::vec2 corner(cx * chunkSize, cz * chunkSize);
			rects.push_back(ClipToChunk({ corner - glm::vec2(t), corner + glm::vec2(t) }));
		}
	}

	for (const glm::ivec2 &p : layout.pillars) {
		glm::vec2 centre = glm::vec2(p) * cellSize;
		rects.push_back({ centre - glm::vec2(pillarSize / 2.0f), centre + glm::vec2(pillarSize / 2.0f) });
	}

	// Nobody walks into a pool, or through a prop
	for (const glm::ivec4 &p : layout.pools) {
		rects.push_back({ glm::vec2(p.x, p.y) * cellSize, glm::vec2(p.z, p.w) * cellSize });
	}
	for (const Prop &p : layout.props) rects.push_back(PropBounds(p));
	return rects;
}

glm::vec2 PuddleLocal(const Puddle &puddle, glm::vec2 point) {
	glm::vec2 d = point - puddle.centre;
	float c = std::cos(puddle.angle), s = std::sin(puddle.angle);
	return glm::vec2(c * d.x + s * d.y, -s * d.x + c * d.y) / puddle.halfSize;
}

float PuddleWetness(glm::vec2 local) {
	float r = glm::length(local);
	if (r < 1e-4f) return 1.0f;
	float a = std::atan2(local.y, local.x);
	float edge = 0.78f + 0.09f * std::sin(3.0f * a + 1.3f) + 0.06f * std::sin(5.0f * a + 0.4f) + 0.04f * std::sin(8.0f * a + 2.1f);
	return glm::clamp((edge - r) * 6.0f, 0.0f, 1.0f);
}

// PCG hash (Jarzynski and Olano 2020): 32 random bits from 32 bits. Small and fast, which is all a flicker needs.
static uint32_t Pcg(uint32_t v) {
	uint32_t state = v * 747796405u + 2891336453u;
	uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

static float PcgUnit(uint32_t v) {
	return (float)Pcg(v) / 4294967295.0f;
}

float PanelBrightness(Light light, uint8_t pattern, float time) {
	if (light == Light::On) return 1.0f;
	if (light != Light::Flickering) return 0.0f;
	uint32_t spell = (uint32_t)(time / 2.0f);
	if (PcgUnit(pattern * 7919u + spell * 104729u) > 0.35f) return 1.0f;    // a calm spell
	uint32_t blink = (uint32_t)(time * 14.0f);
	return PcgUnit(pattern * 15485863u + blink * 32452843u) < 0.5f ? 0.08f : 1.0f;
}
