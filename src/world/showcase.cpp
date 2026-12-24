#include <world/showcase.h>
#include <world/hash.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>

static const Showcase *inUse = NULL;

void UseShowcase(const Showcase *showcase) {
	inUse = showcase;
}

const Showcase *ShowcaseInUse() {
	return inUse;
}

namespace {

const int side = 2 * Showcase::cells + 1;    // characters in a line of the plan, and lines in the plan
const char *zoneNames[zoneCount] = { "YellowRooms", "PillarHall", "Overgrowth", "DarkSector", "FloodedTiles" };
const char *propNames[propKindCount] = { "GlassLily", "OfficeChair", "Desk", "FilingCabinet", "WetFloorSign",
	"TrafficCone", "MopBucket", "CardboardBoxes", "WaterCooler", "VendingMachine", "CrtTelevision", "Glowcaps", "Tendril",
	"WatcherBloom" };
const float degrees = 3.14159265f / 180.0f;    // radians in a degree

}

void Showcase::setWallX(int x, int z, char c) {
	const int row = z / chunkCells, lz = z % chunkCells;
	// The chunk east of the edge has it, and so does the chunk west of it when the edge is on the border between them
	if (x < cells) layouts_[row][x / chunkCells].wallX[lz][x % chunkCells] = c != ' ';
	if (x > 0 && x % chunkCells == 0) layouts_[row][x / chunkCells - 1].wallX[lz][chunkCells] = c != ' ';
	// A mirror is on the face that looks into a chunk's own cells, and that chunk builds it: towards -x, the chunk of the
	// cell west of the edge; towards +x, the chunk of the cell east of it
	const int west = (x - 1) / chunkCells, east = x / chunkCells;
	if (c == '<') layouts_[row][west].mirrorX[lz][x - west * chunkCells] |= 1;
	if (c == '>') layouts_[row][east].mirrorX[lz][x - east * chunkCells] |= 2;
}

void Showcase::setWallZ(int x, int z, char c) {
	const int column = x / chunkCells, lx = x % chunkCells;
	if (z < cells) layouts_[z / chunkCells][column].wallZ[z % chunkCells][lx] = c != ' ';
	if (z > 0 && z % chunkCells == 0) layouts_[z / chunkCells - 1][column].wallZ[chunkCells][lx] = c != ' ';
	const int north = (z - 1) / chunkCells, south = z / chunkCells;
	if (c == '^') layouts_[north][column].mirrorZ[z - north * chunkCells][lx] |= 1;
	if (c == 'v') layouts_[south][column].mirrorZ[z - south * chunkCells][lx] |= 2;
}

bool Showcase::readPlan(const std::vector<std::string> &plan, int firstLine, std::string &error) {
	for (int r = 0; r < side; ++r) {
		const std::string &line = plan[r];
		if ((int)line.size() != side) {
			error = std::to_string(firstLine + r) + ": a line of the plan has " + std::to_string(side) + " characters, not "
				+ std::to_string(line.size());
			return false;
		}
		for (int c = 0; c < side; ++c) {
			const char ch = line[c];
			std::string wrong;    // what is wrong with this character, if anything
			if (r % 2 == 0 && c % 2 == 0) {
				// A corner: a pillar, which stands free of the walls, or none
				const int x = c / 2, z = r / 2;
				if (ch == 'O') {
					const bool walls = (r > 0 && plan[r - 1][c] != ' ') || (r + 1 < side && plan[r + 1][c] != ' ')
						|| (c > 0 && line[c - 1] != ' ') || (c + 1 < side && line[c + 1] != ' ');
					if (x % chunkCells == 0 || z % chunkCells == 0) wrong = "a pillar on a chunk's border";
					else if (walls) wrong = "a pillar touching a wall";
					else chunkOf(x, z).pillars.push_back(glm::ivec2(x % chunkCells, z % chunkCells));
				}
			} else if (r % 2 == 0) {
				// An edge along x, at z = r / 2, beside cell column (c - 1) / 2
				const int x = (c - 1) / 2, z = r / 2;
				const bool outer = z == 0 || z == cells;
				if (std::string(" -^v").find(ch) == std::string::npos) wrong = "not an edge along x (-, ^, v or a space)";
				else if (outer && ch == ' ') wrong = "an opening in the level's outer wall";
				else if ((z == 0 && ch == '^') || (z == cells && ch == 'v')) wrong = "a mirror facing out of the level";
				else setWallZ(x, z, ch);
			} else if (c % 2 == 0) {
				// An edge along z, at x = c / 2, beside cell row (r - 1) / 2
				const int x = c / 2, z = (r - 1) / 2;
				const bool outer = x == 0 || x == cells;
				if (std::string(" |<>").find(ch) == std::string::npos) wrong = "not an edge along z (|, <, > or a space)";
				else if (outer && ch == ' ') wrong = "an opening in the level's outer wall";
				else if ((x == 0 && ch == '<') || (x == cells && ch == '>')) wrong = "a mirror facing out of the level";
				else setWallX(x, z, ch);
			} else {
				// A cell: its ceiling panel. A flickering one fails in a pattern of its own, from the cell's hash.
				const int x = (c - 1) / 2, z = (r - 1) / 2;
				ChunkLayout &layout = chunkOf(x, z);
				Light &light = layout.light[z % chunkCells][x % chunkCells];
				if (ch == 'o') light = Light::On;
				else if (ch == '*') light = Light::Flickering;
				else if (ch == 'x') light = Light::Off;
				else if (ch != ' ') wrong = "not a cell (o, *, x or a space)";
				layout.flicker[z % chunkCells][x % chunkCells] = (uint8_t)(Hash(0, x, z, Purpose::Lights) & 255);
			}
			if (!wrong.empty()) {
				error = std::to_string(firstLine + r) + ", character " + std::to_string(c + 1) + " ('" + std::string(1, ch) + "'): " + wrong;
				return false;
			}
		}
	}
	return true;
}

bool Showcase::load(const std::string &path, std::string &error) {
	std::ifstream file(path);
	if (!file) {
		error = "Could not read the showcase level, " + path;
		return false;
	}
	for (int z = 0; z < chunks; ++z) {
		for (int x = 0; x < chunks; ++x) {
			layouts_[z][x] = ChunkLayout();
			layouts_[z][x].coord = ChunkCoord{ x, z };
		}
	}

	bool zonesRead = false, planRead = false;
	std::vector<std::pair<int, glm::ivec4>> pools;    // each pool's line, and its cells counted from the level's corner
	int number = 0;                                   // of the line read last
	std::string line;
	auto fail = [&](const std::string &what) {
		error = path + ":" + std::to_string(number) + ": " + what;
		return false;
	};
	auto readLine = [&]() {
		if (!std::getline(file, line)) return false;
		++number;
		if (!line.empty() && line.back() == '\r') line.pop_back();    // a file saved on Windows
		return true;
	};
	while (readLine()) {
		std::istringstream words(line);
		std::string word;
		if (!(words >> word) || word[0] == '#') continue;
		if (word == "zones") {
			for (int i = 0; i < chunks * chunks; ++i) {
				std::string name;
				words >> name;
				int zone = 0;
				while (zone < zoneCount && name != zoneNames[zone]) ++zone;
				if (zone == zoneCount) return fail("not a zone: " + name);
				layouts_[i / chunks][i % chunks].zone = (Zone)zone;
			}
			zonesRead = true;
		} else if (word == "plan") {
			std::vector<std::string> plan;
			const int first = number + 1;
			while ((int)plan.size() < side && readLine()) plan.push_back(line);
			if ((int)plan.size() < side) return fail("the plan has fewer than " + std::to_string(side) + " lines");
			if (!readPlan(plan, first, error)) {
				error = path + ":" + error;
				return false;
			}
			planRead = true;
		} else if (word == "pool") {
			glm::ivec4 p;
			if (!(words >> p.x >> p.y >> p.z >> p.w)) return fail("a pool is: pool x0 z0 x1 z1");
			if (p.x < 0 || p.y < 0 || p.z > cells || p.w > cells || p.x >= p.z || p.y >= p.w
				|| p.x / chunkCells != (p.z - 1) / chunkCells || p.y / chunkCells != (p.w - 1) / chunkCells)
				return fail("a pool must be inside one chunk of the level");
			pools.push_back(std::make_pair(number, p));
		} else if (word == "puddle") {
			float x, z, angle;
			glm::vec2 halfSize;
			if (!(words >> x >> z >> halfSize.x >> halfSize.y >> angle)) return fail("a puddle is: puddle x z hx hz angle");
			const glm::ivec2 cell((int)std::floor(x / cellSize), (int)std::floor(z / cellSize));
			if (cell.x < 0 || cell.y < 0 || cell.x >= cells || cell.y >= cells) return fail("a puddle outside the level");
			// The wet part reaches at most 0.97 of the larger half size from the centre (PuddleWetness): inside the cell,
			// clear of the walls on its edges
			const float reach = 0.97f * std::max(halfSize.x, halfSize.y), low = 0.5f * wallThickness, high = cellSize - low;
			const glm::vec2 in = glm::vec2(x, z) - glm::vec2(cell) * cellSize;
			if (in.x - reach < low || in.x + reach > high || in.y - reach < low || in.y + reach > high) return fail("a puddle that does not fit in its cell");
			ChunkLayout &layout = chunkOf(cell.x, cell.y);
			const glm::ivec2 local = cell % chunkCells;
			for (const Puddle &other : layout.puddles) {
				if (other.cell == local) return fail("a second puddle in a cell");
			}
			const glm::vec2 corner = glm::vec2(cell / chunkCells) * chunkSize;    // the chunk's corner, in metres
			layout.puddles.push_back(Puddle{ local, glm::vec2(x, z) - corner, halfSize, angle * degrees });
		} else if (word == "prop") {
			std::string name;
			float x, z, yaw;
			if (!(words >> name >> x >> z >> yaw)) return fail("a prop is: prop kind x z yaw");
			int kind = 0;
			while (kind < propKindCount && name != propNames[kind]) ++kind;
			if (kind == propKindCount) return fail("not a kind of prop: " + name);
			const glm::ivec2 chunk((int)std::floor(x / chunkSize), (int)std::floor(z / chunkSize));
			if (chunk.x < 0 || chunk.y < 0 || chunk.x >= chunks || chunk.y >= chunks) return fail("a prop outside the level");
			layouts_[chunk.y][chunk.x].props.push_back(Prop{ (PropKind)kind, glm::vec2(x, z) - glm::vec2(chunk) * chunkSize, yaw * degrees });
		} else {
			return fail("not a line of a level: " + word);
		}
	}
	if (!zonesRead || !planRead) return fail("a level needs its zones and its plan");

	// The pools, now that the walls and pillars are known: in no wall's way, and no pillar's
	for (const std::pair<int, glm::ivec4> &entry : pools) {
		number = entry.first;
		const glm::ivec4 p = entry.second;
		ChunkLayout &layout = chunkOf(p.x, p.y);
		const glm::ivec2 corner = glm::ivec2(p.x, p.y) / chunkCells * chunkCells;
		const glm::ivec4 local(p.x - corner.x, p.y - corner.y, p.z - corner.x, p.w - corner.y);
		for (int z = local.y; z < local.w; ++z) {
			for (int x = local.x; x < local.z; ++x) {
				if (layout.wallX[z][x] || layout.wallX[z][x + 1] || layout.wallZ[z][x] || layout.wallZ[z + 1][x]) return fail("a pool with a wall on an edge of its cells");
			}
		}
		for (const glm::ivec2 &pillar : layout.pillars) {
			if (pillar.x >= local.x && pillar.x <= local.z && pillar.y >= local.y && pillar.y <= local.w) return fail("a pool with a pillar at a corner of its cells");
		}
		layout.pools.push_back(local);
	}
	return true;
}

void Showcase::borderX(int64_t x, int64_t z, bool open[chunkCells]) const {
	// The outer borders are walls all along; the one between the level's chunks is as the plan draws it
	for (int i = 0; i < chunkCells; ++i) open[i] = x == 1 && z >= 0 && z < chunks && !layouts_[z][0].wallX[i][chunkCells];
}

void Showcase::borderZ(int64_t x, int64_t z, bool open[chunkCells]) const {
	for (int i = 0; i < chunkCells; ++i) open[i] = z == 1 && x >= 0 && x < chunks && !layouts_[0][x].wallZ[chunkCells][i];
}
