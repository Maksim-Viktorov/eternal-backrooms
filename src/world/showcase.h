#pragma once

#include <world/chunk.h>

#include <string>
#include <vector>

// The showcase level of the flythrough (--demo, src/app/flythrough.h): the 2 x 2 chunks from chunk (0, 0) to chunk
// (1, 1), drawn by hand in a text file instead of generated, so that every feature of the maze is in one place for the
// camera to fly past. Round it the generated maze goes on as usual. A wall seals the level off from it, so that none of
// the generator's doorways opens into a room drawn here.
//
// The file (assets/demo/showcase.txt) holds, besides comments (#) and empty lines:
//   zones nw ne sw se    the zones of the north-west, north-east, south-west and south-east chunks, named as in Zone
//   plan                 followed by the plan, 65 lines of 65 characters: a cell corner on every second character of
//                        every second line, with the edges between them, and each cell between four edges. A corner is
//                        O for a pillar, anything else for none. An edge is | or - for a wall, a space for none, and
//                        < > ^ v for a wall whose face towards -x, +x, -z or +z is a mirror. A cell is o for a panel
//                        that is on, * for one that flickers, x for a dead one, and a space for none.
//                        x runs east along a line, z south down the lines, as everywhere in the maze.
//   pool x0 z0 x1 z1     a pool over the cells [x0, x1) x [z0, z1), counted from the level's corner, in one chunk, with
//                        no wall or pillar on any edge or corner of its cells
//   puddle x z hx hz a   a wet patch of carpet: its centre (metres from the level's corner), its half sizes (metres)
//                        and its turn (degrees), all inside one cell, at most one in a cell
//   prop kind x z yaw    a prop or plant, named as in PropKind, standing at (x, z) metres, its front turned yaw degrees
//                        from +z towards +x
class Showcase {
public:
	static const int chunks = 2;                     // along x and along z
	static const int cells = chunks * chunkCells;    // 32

	// Read the level; false, with what is wrong in `error`, if it cannot be read or is not a level as above
	bool load(const std::string &path, std::string &error);

	// Whether a chunk is one of the level's
	static bool contains(ChunkCoord coord) {
		return coord.x >= 0 && coord.x < chunks && coord.z >= 0 && coord.z < chunks;
	}

	// The layout of one of the level's chunks, without its corner posts, which the generator adds as for any chunk
	const ChunkLayout &layout(ChunkCoord coord) const { return layouts_[coord.z][coord.x]; }

	// The cells without a wall on a border that touches the level, as BorderX and BorderZ in world/chunk.cpp give them:
	// the border at x = x * 40 m beside chunk row z, and the border at z = z * 40 m beside chunk column x
	void borderX(int64_t x, int64_t z, bool open[chunkCells]) const;
	void borderZ(int64_t x, int64_t z, bool open[chunkCells]) const;

private:
	bool readPlan(const std::vector<std::string> &plan, int firstLine, std::string &error);
	void setWallX(int x, int z, char c);    // the edge at x = 0..32 beside cell row z, from its character
	void setWallZ(int x, int z, char c);    // the edge at z = 0..32 beside cell column x
	ChunkLayout &chunkOf(int cellX, int cellZ) { return layouts_[cellZ / chunkCells][cellX / chunkCells]; }

	ChunkLayout layouts_[chunks][chunks];    // [z][x]
};

// The level that the maze generator (world/chunk.h) builds the level's chunks, and the borders round them, from: none
// (NULL) unless the flythrough is playing. Set it before any chunk is built, and leave it: the world's worker thread
// reads it.
void UseShowcase(const Showcase *showcase);
const Showcase *ShowcaseInUse();
