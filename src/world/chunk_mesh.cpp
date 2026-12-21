#include <world/chunk_mesh.h>

#include <world/props.h>

#include <cmath>

// Each one divides 40 m, or is a whole number of 0.625 m ceiling tiles, so textures carry on across chunk borders
const float materialRepeat[materialCount] = {
	1.25f,    // Wallpaper: 8 columns of pattern
	2.5f,     // Carpet
	3.75f,    // CeilingTiles: 6 x 6 tiles of 0.625 m, lined up with the cells and the panels
	1.0f,     // PanelDiffuser: stretched over each panel instead
	2.5f,     // Concrete
	1.25f,    // PoolTiles: 8 x 8 tiles of 15.6 cm
	2.5f,     // Mirror, WetCarpet, Water, Glass and Stem: plain colours, or (WetCarpet) coordinates of their own
	2.5f,
	2.5f,
	2.5f,
	2.5f,
	1.0f,     // Creature: its texture is an atlas of flat colours, spread over the monster's model
	1.0f,     // Painted, Glossy and Glowing: the palette, each vertex at the middle of its colour's square
	1.0f,
	1.0f,
};

ZoneLook LookOf(Zone zone) {
	switch (zone) {
	case Zone::DarkSector: return { Concrete, Concrete };
	case Zone::FloodedTiles: return { PoolTiles, PoolTiles };
	default: return { Wallpaper, Carpet };
	}
}

// The six ways a face of an axis-aligned box can face
enum Facing { MinusX, PlusX, MinusY, PlusY, MinusZ, PlusZ };

// Add one face of the axis-aligned box [lo, hi], facing outwards: two triangles whose corners go counter-clockwise
// as seen from outside. The texture coordinates come from where the face is in the chunk, so neighbouring faces
// line up: u runs to the right as you look at the face, and on walls v runs down from the ceiling.
static void AddFace(ChunkMesh &mesh, glm::vec3 lo, glm::vec3 hi, Facing facing, Material material) {
	glm::vec3 c[4];    // bottom-left, bottom-right, top-right, top-left, as seen from outside
	glm::vec3 normal, right;
	switch (facing) {
	case PlusX:
		c[0] = glm::vec3(hi.x, lo.y, hi.z); c[1] = glm::vec3(hi.x, lo.y, lo.z);
		c[2] = glm::vec3(hi.x, hi.y, lo.z); c[3] = glm::vec3(hi.x, hi.y, hi.z);
		normal = glm::vec3(1, 0, 0); right = glm::vec3(0, 0, -1);
		break;
	case MinusX:
		c[0] = glm::vec3(lo.x, lo.y, lo.z); c[1] = glm::vec3(lo.x, lo.y, hi.z);
		c[2] = glm::vec3(lo.x, hi.y, hi.z); c[3] = glm::vec3(lo.x, hi.y, lo.z);
		normal = glm::vec3(-1, 0, 0); right = glm::vec3(0, 0, 1);
		break;
	case PlusZ:
		c[0] = glm::vec3(lo.x, lo.y, hi.z); c[1] = glm::vec3(hi.x, lo.y, hi.z);
		c[2] = glm::vec3(hi.x, hi.y, hi.z); c[3] = glm::vec3(lo.x, hi.y, hi.z);
		normal = glm::vec3(0, 0, 1); right = glm::vec3(1, 0, 0);
		break;
	case MinusZ:
		c[0] = glm::vec3(hi.x, lo.y, lo.z); c[1] = glm::vec3(lo.x, lo.y, lo.z);
		c[2] = glm::vec3(lo.x, hi.y, lo.z); c[3] = glm::vec3(hi.x, hi.y, lo.z);
		normal = glm::vec3(0, 0, -1); right = glm::vec3(-1, 0, 0);
		break;
	case PlusY:     // seen from above, with -z at the top
		c[0] = glm::vec3(lo.x, hi.y, hi.z); c[1] = glm::vec3(hi.x, hi.y, hi.z);
		c[2] = glm::vec3(hi.x, hi.y, lo.z); c[3] = glm::vec3(lo.x, hi.y, lo.z);
		normal = glm::vec3(0, 1, 0); right = glm::vec3(1, 0, 0);
		break;
	case MinusY:    // seen from below, with -z at the top
		c[0] = glm::vec3(hi.x, lo.y, hi.z); c[1] = glm::vec3(lo.x, lo.y, hi.z);
		c[2] = glm::vec3(lo.x, lo.y, lo.z); c[3] = glm::vec3(hi.x, lo.y, lo.z);
		normal = glm::vec3(0, -1, 0); right = glm::vec3(-1, 0, 0);
		break;
	}

	uint32_t first = (uint32_t)mesh.vertices.size();
	for (int i = 0; i < 4; ++i) {
		glm::vec2 uv;
		if (material == PanelDiffuser) {
			uv = glm::vec2((c[i].x - lo.x) / (hi.x - lo.x), (c[i].z - lo.z) / (hi.z - lo.z));    // the whole image once
		} else if (normal.y != 0.0f) {
			uv = glm::vec2(glm::dot(c[i], right), c[i].z) / materialRepeat[material];
		} else {
			uv = glm::vec2(glm::dot(c[i], right), ceilingHeight - c[i].y) / materialRepeat[material];
		}
		mesh.vertices.push_back({ c[i], normal, uv, (float)material });
	}
	mesh.indices.insert(mesh.indices.end(), { first, first + 1, first + 2, first, first + 2, first + 3 });
}

ChunkMesh BuildChunkMesh(const ChunkLayout &layout) {
	ChunkMesh mesh;
	const int n = chunkCells;
	const float s = cellSize, t = wallThickness / 2.0f, h = ceilingHeight;
	ZoneLook look = LookOf(layout.zone);

	// Floor: one quad for each run of plain floor along a row of cells; the walls stand on it. There is none over a pool.
	// A cell with a puddle has a quad of its own, whose texture coordinates are the puddle's own coordinates,
	// from which shaders/gbuffer.frag works out how wet each point is (the carpet's coordinates come from the position).
	int puddleAt[chunkCells][chunkCells];
	bool pool[chunkCells][chunkCells];
	for (int z = 0; z < n; ++z) {
		for (int x = 0; x < n; ++x) {
			puddleAt[z][x] = -1;
			pool[z][x] = PoolAt(layout, x, z);
		}
	}
	for (size_t i = 0; i < layout.puddles.size(); ++i) puddleAt[layout.puddles[i].cell.y][layout.puddles[i].cell.x] = (int)i;
	for (int z = 0; z < n; ++z) {
		for (int x = 0; x < n;) {
			if (pool[z][x]) {
				++x;
				continue;
			}
			if (puddleAt[z][x] >= 0) {
				const Puddle &puddle = layout.puddles[puddleAt[z][x]];
				uint32_t first = (uint32_t)mesh.vertices.size();
				AddFace(mesh, glm::vec3(x * s, 0.0f, z * s), glm::vec3((x + 1) * s, 0.0f, (z + 1) * s), PlusY, WetCarpet);
				for (uint32_t i = first; i < first + 4; ++i) {
					WorldVertex &v = mesh.vertices[i];
					v.uv = PuddleLocal(puddle, glm::vec2(v.position.x, v.position.z));
				}
				++x;
				continue;
			}
			int end = x;
			while (end < n && puddleAt[z][end] < 0 && !pool[z][end]) ++end;
			AddFace(mesh, glm::vec3(x * s, 0.0f, z * s), glm::vec3(end * s, 0.0f, (z + 1) * s), PlusY, look.floor);
			x = end;
		}
	}

	// Pools: a floor of tiles poolDepth down, and four sides of tiles facing in. The water is not part of the mesh:
	// it is see-through, so the renderer draws it after the lighting.
	for (const glm::ivec4 &p : layout.pools) {
		const float x0 = p.x * s, z0 = p.y * s, x1 = p.z * s, z1 = p.w * s, d = -poolDepth;
		AddFace(mesh, glm::vec3(x0, d, z0), glm::vec3(x1, d, z1), PlusY, PoolTiles);
		AddFace(mesh, glm::vec3(x0, d, z0), glm::vec3(x0, 0.0f, z1), PlusX, PoolTiles);
		AddFace(mesh, glm::vec3(x1, d, z0), glm::vec3(x1, 0.0f, z1), MinusX, PoolTiles);
		AddFace(mesh, glm::vec3(x0, d, z0), glm::vec3(x1, 0.0f, z0), PlusZ, PoolTiles);
		AddFace(mesh, glm::vec3(x0, d, z1), glm::vec3(x1, 0.0f, z1), MinusZ, PoolTiles);
	}

	// Ceiling: every cell is cut into the same 3 x 3 pieces, the middle one being the panel's place.
	// As all cells are cut alike, neighbouring pieces always share their corners, so no cracks can open between them.
	// The panel is 1.25 m x 0.625 m, two ceiling tiles, lined up with the tile grid.
	const float cutX[4] = { 0.0f, 0.625f, 1.875f, s };
	const float cutZ[4] = { 0.0f, 0.625f, 1.25f, s };
	for (int z = 0; z < n; ++z) {
		for (int x = 0; x < n; ++x) {
			for (int j = 0; j < 3; ++j) {
				for (int i = 0; i < 3; ++i) {
					glm::vec3 lo(x * s + cutX[i], h, z * s + cutZ[j]), hi(x * s + cutX[i + 1], h, z * s + cutZ[j + 1]);
					if (i == 1 && j == 1 && layout.light[z][x] != Light::None) {
						AddFace(mesh, lo, hi, MinusY, PanelDiffuser);    // how bright it shines comes from the light grid
					} else {
						AddFace(mesh, lo, hi, MinusY, CeilingTiles);
					}
				}
			}
		}
	}

	// Walls: each wall edge is a box between the posts at its two ends, as thick as a wall.
	// Of a border wall, only the half on this chunk's side is built; the neighbour builds the other half.
	// The top is drawn too, for the map view from above; from inside, the ceiling hides it.
	for (int z = 0; z < n; ++z) {
		for (int x = 0; x <= n; ++x) {
			if (!layout.wallX[z][x]) continue;
			glm::vec3 lo(glm::max(x * s - t, 0.0f), 0.0f, z * s + t), hi(glm::min(x * s + t, chunkSize), h, (z + 1) * s - t);
			if (x > 0) AddFace(mesh, lo, hi, MinusX, (layout.mirrorX[z][x] & 1) ? Mirror : look.walls);
			if (x < n) AddFace(mesh, lo, hi, PlusX, (layout.mirrorX[z][x] & 2) ? Mirror : look.walls);
			AddFace(mesh, lo, hi, PlusY, look.walls);
		}
	}
	for (int z = 0; z <= n; ++z) {
		for (int x = 0; x < n; ++x) {
			if (!layout.wallZ[z][x]) continue;
			glm::vec3 lo(x * s + t, 0.0f, glm::max(z * s - t, 0.0f)), hi((x + 1) * s - t, h, glm::min(z * s + t, chunkSize));
			if (z > 0) AddFace(mesh, lo, hi, MinusZ, (layout.mirrorZ[z][x] & 1) ? Mirror : look.walls);
			if (z < n) AddFace(mesh, lo, hi, PlusZ, (layout.mirrorZ[z][x] & 2) ? Mirror : look.walls);
			AddFace(mesh, lo, hi, PlusY, look.walls);
		}
	}

	// Posts: a side of a post shows where no wall edge joins it there, unless it lies on the chunk's border
	for (int z = 0; z <= n; ++z) {
		for (int x = 0; x <= n; ++x) {
			if (!PostAt(layout, x, z)) continue;
			glm::vec3 lo(glm::max(x * s - t, 0.0f), 0.0f, glm::max(z * s - t, 0.0f));
			glm::vec3 hi(glm::min(x * s + t, chunkSize), h, glm::min(z * s + t, chunkSize));
			if (x > 0 && !layout.wallZ[z][x - 1]) AddFace(mesh, lo, hi, MinusX, look.walls);
			if (x < n && !layout.wallZ[z][x]) AddFace(mesh, lo, hi, PlusX, look.walls);
			if (z > 0 && !layout.wallX[z - 1][x]) AddFace(mesh, lo, hi, MinusZ, look.walls);
			if (z < n && !layout.wallX[z][x]) AddFace(mesh, lo, hi, PlusZ, look.walls);
			AddFace(mesh, lo, hi, PlusY, look.walls);
		}
	}

	// Pillars
	for (const glm::ivec2 &p : layout.pillars) {
		glm::vec3 half(pillarSize / 2.0f, 0.0f, pillarSize / 2.0f);
		glm::vec3 lo = glm::vec3(p.x * s, 0.0f, p.y * s) - half, hi = glm::vec3(p.x * s, h, p.y * s) + half;
		for (Facing f : { MinusX, PlusX, MinusZ, PlusZ, PlusY }) AddFace(mesh, lo, hi, f, look.walls);
	}

	// The props, turned and moved to where they stand (but not the glass lilies, which the renderer draws itself, for
	// their glass)
	for (const Prop &p : layout.props) {
		if (p.kind == PropKind::GlassLily) continue;
		const ChunkMesh &prop = PropMeshOf(p.kind).mesh;
		const float cosYaw = std::cos(p.yaw), sinYaw = std::sin(p.yaw);
		auto turn = [&](glm::vec3 v) { return glm::vec3(cosYaw * v.x + sinYaw * v.z, v.y, -sinYaw * v.x + cosYaw * v.z); };
		const uint32_t first = (uint32_t)mesh.vertices.size();
		for (WorldVertex v : prop.vertices) {
			v.position = turn(v.position) + glm::vec3(p.position.x, 0.0f, p.position.y);
			v.normal = turn(v.normal);
			mesh.vertices.push_back(v);
		}
		for (uint32_t i : prop.indices) mesh.indices.push_back(first + i);
	}
	return mesh;
}
