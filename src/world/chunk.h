#pragma once

#include <world/collision.h>

#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

// The maze: an endless grid of chunks, each 16 x 16 cells, built from the seed alone.
//
// A cell is 2.5 m square. Walls stand on the edges between cells, so an edge either has a wall or not,
// and a doorway is simply an edge without one. Walls, posts and pillars all go from the floor to the ceiling.
// Every random choice comes from a hash of the seed and coordinates (world/hash.h),
// so a chunk comes out exactly the same every time it is built.

const int chunkCells = 16;
const float cellSize = 2.5f;                       // metres
const float chunkSize = chunkCells * cellSize;     // 40 m
const float wallThickness = 0.12f;
const float ceilingHeight = 2.7f;
const float pillarSize = 0.6f;
const float poolDepth = 0.45f;      // a pool's floor is this far below the floor around it
const float waterLevel = -0.06f;    // and its water's surface is this high (just below the rim)

// A chunk's place in the grid. The coordinates are 64-bit, so the maze reaches 3.7 x 10^20 m in every direction.
struct ChunkCoord {
	int64_t x = 0;
	int64_t z = 0;
};
inline bool operator==(ChunkCoord a, ChunkCoord b) { return a.x == b.x && a.z == b.z; }
inline bool operator!=(ChunkCoord a, ChunkCoord b) { return !(a == b); }
inline bool operator<(ChunkCoord a, ChunkCoord b) { return a.x < b.x || (a.x == b.x && a.z < b.z); }

enum class Zone : uint8_t { YellowRooms, PillarHall, Overgrowth, DarkSector, FloodedTiles };
const int zoneCount = 5;
const char *ZoneName(Zone zone);

// The zone of a chunk. Zones come from slowly changing noise, so each one spans several chunks.
Zone ZoneAt(uint64_t seed, ChunkCoord coord);

// A cell's ceiling panel
enum class Light : uint8_t { None, On, Flickering, Off };

// A wet patch on the carpet, inside one cell: an irregular blob around `centre`, stretched to `halfSize` along its own
// axes, which are turned by `angle` from x and z
struct Puddle {
	glm::ivec2 cell;       // counted in cells from the chunk's corner
	glm::vec2 centre;      // metres from the chunk's corner
	glm::vec2 halfSize;    // metres
	float angle;           // radians
};
inline bool operator==(const Puddle &a, const Puddle &b) {
	return a.cell == b.cell && a.centre == b.centre && a.halfSize == b.halfSize && a.angle == b.angle;
}

// Things that stand in the maze; their meshes are made in world/props.cpp, but for the living plants, the tendrils
// that hang from the ceiling and the watcher blooms, which src/creatures/plants.h brings to life
enum class PropKind : uint8_t {
	GlassLily, OfficeChair, Desk, FilingCabinet, WetFloorSign, TrafficCone, MopBucket, CardboardBoxes, WaterCooler,
	VendingMachine, CrtTelevision, Glowcaps, Tendril, WatcherBloom
};
const int propKindCount = 14;
struct Prop {
	PropKind kind;
	glm::vec2 position;    // where it stands on the floor, in metres from the chunk's corner
	float yaw = 0.0f;      // radians: its front, +z in its mesh, turned towards (sin yaw, cos yaw)
};
inline bool operator==(const Prop &a, const Prop &b) { return a.kind == b.kind && a.position == b.position && a.yaw == b.yaw; }

// Where a point (metres from the chunk's corner) is in a puddle's own coordinates, in which its half sizes are 1
glm::vec2 PuddleLocal(const Puddle &puddle, glm::vec2 point);

// How wet a puddle is at a point given in its own coordinates, from 0 (dry) to 1: a blob whose edge wanders in and out
// and fades over a few centimetres. It is 0 beyond 0.97 of the half sizes. shaders/gbuffer.frag has the same function.
float PuddleWetness(glm::vec2 local);

struct ChunkLayout {
	ChunkCoord coord;
	Zone zone = Zone::YellowRooms;

	// Walls on cell edges, true where there is a wall.
	// wallX[z][x]: the edge at x = 0..16 (counted in cells) beside cell row z. It runs along z.
	// wallZ[z][x]: the edge at z = 0..16 beside cell column x. It runs along x.
	// The edges at 0 and 16 are the chunk's borders, and the neighbouring chunk has the same ones.
	bool wallX[chunkCells][chunkCells + 1] = {};
	bool wallZ[chunkCells + 1][chunkCells] = {};

	// Whether a post stands at each corner of the chunk: cornerPost[z][x], where 0 is the low side and 1 the high side.
	// It can depend on walls of the other three chunks at that corner, so the generator works it out separately.
	bool cornerPost[2][2] = {};

	// Square pillars, at cell corners: (x, z) counted in cells
	std::vector<glm::ivec2> pillars;

	// Mirrors on wall faces, for the edges of wallX and wallZ: bit 0 if the face towards -x (or -z) is a mirror,
	// bit 1 if the face towards +x (or +z) is. Only faces that look into the chunk's own cells are ever mirrors,
	// as each chunk builds only those faces of the walls on its borders.
	uint8_t mirrorX[chunkCells][chunkCells + 1] = {};
	uint8_t mirrorZ[chunkCells + 1][chunkCells] = {};

	// Wet patches on the carpet, at most one in a cell
	std::vector<Puddle> puddles;

	// Pools in the Flooded Tiles: rectangles of cells, (x0, z0) to (x1, z1), the second corner left out. Each fills
	// the inside of a room and leaves a ring of floor round it, so the room's doorways stay connected.
	std::vector<glm::ivec4> pools;

	// What stands in the chunk: glass lilies in the Overgrowth and the showcase room. Each stands near a corner of
	// a cell, at least 0.6 m from the lines through the cell's middle, so walking straight from one cell's middle to
	// the next never meets one.
	std::vector<Prop> props;

	// Each cell's ceiling panel, and the pattern a flickering one follows
	Light light[chunkCells][chunkCells] = {};
	uint8_t flicker[chunkCells][chunkCells] = {};
};

// Build a chunk from the seed and its coordinates
ChunkLayout GenerateChunk(uint64_t seed, ChunkCoord coord);

// Whether the cell (x, z) of a chunk is part of a pool
bool PoolAt(const ChunkLayout &layout, int x, int z);

// The nearest cell to (x, z) that is not in a pool, for landing after a teleport (pools are never more than a few cells
// across, and always inside a room, so there is one nearby in the same chunk)
glm::ivec2 NearestDryCell(const ChunkLayout &layout, glm::ivec2 cell);

// How brightly a ceiling panel shines at a moment, in seconds of game time: 1 when on, 0 when off or absent.
// A flickering one has two-second spells in which it stutters, blinking on and off 14 times a second;
// its pattern (from the chunk's hash) makes every panel fail differently.
float PanelBrightness(Light light, uint8_t pattern, float time);

// The spawn chunk (0, 0) always has a showcase room in this corner: cells [0, 4) x [0, 4)
const int showcaseCells = 4;

// Whether a post stands at the cell corner (x, z), where x and z are 0..16.
// A post is the short square column that closes a wall's end, or fills the corner where walls meet.
bool PostAt(const ChunkLayout &layout, int x, int z);

// The chunk's walls, posts, pillars, pools and props as rectangles for collision, in metres from the chunk's corner.
// They cover exactly the walls, posts and pillars that the chunk's mesh draws, the pools, and a square round each prop,
// and nothing outside the chunk.
std::vector<Rect> ChunkWalls(const ChunkLayout &layout);
