#include <rt/trace.h>

#include <world/chunk_mesh.h>
#include <world/hash.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

using namespace CellBits;

const float infinity = std::numeric_limits<float>::infinity();
thread_local uint64_t raysTraced = 0;
const float edgeTolerance = 1e-4f;    // metres along the ray: a hit this close to a cell's edge counts on both sides

// A solid part of a cell: a box from the floor to the ceiling, given by its corners seen from above, in metres from the
// cell's corner. Walls stand on the cell's edges, and posts and pillars at its corners, each shared with the
// neighbouring cells; a cell holds the part that is inside its own square. Together the parts make up exactly what
// the chunks' meshes draw (world/chunk_mesh.cpp), as a wall's ends always meet posts.
struct Solid {
	uint32_t bit;          // the cell's flag that says it is there
	glm::vec2 lo, hi;
	uint32_t mirrorBit;    // for a wall: the flag that says its face towards the cell's middle is a mirror
	int across;            // for a wall: the axis that face looks along (0 for x, 2 for z); -1 for posts and pillars
};

const float s = cellSize, w = wallThickness / 2.0f, p = pillarSize / 2.0f;
const Solid solids[12] = {
	{ wallWest, { 0.0f, w }, { w, s - w }, mirrorWest, 0 },
	{ wallEast, { s - w, w }, { s, s - w }, mirrorEast, 0 },
	{ wallNorth, { w, 0.0f }, { s - w, w }, mirrorNorth, 2 },
	{ wallSouth, { w, s - w }, { s - w, s }, mirrorSouth, 2 },
	{ postNorthWest, { 0.0f, 0.0f }, { w, w }, 0, -1 },
	{ postNorthEast, { s - w, 0.0f }, { s, w }, 0, -1 },
	{ postSouthWest, { 0.0f, s - w }, { w, s }, 0, -1 },
	{ postSouthEast, { s - w, s - w }, { s, s }, 0, -1 },
	{ pillarNorthWest, { 0.0f, 0.0f }, { p, p }, 0, -1 },
	{ pillarNorthEast, { s - p, 0.0f }, { s, p }, 0, -1 },
	{ pillarSouthWest, { 0.0f, s - p }, { p, s }, 0, -1 },
	{ pillarSouthEast, { s - p, s - p }, { s, s }, 0, -1 },
};
const uint32_t solidBits = 0xF | (0xFF << 8);

// Where the ray enters the box [lo, hi] (the slab test, as HitsBox in rt/bvh.h), and along which axis.
// False if it misses the box, or starts inside it.
bool EntersBox(const Ray &ray, glm::vec3 lo, glm::vec3 hi, float tMin, float tMax, float &t, int &axis) {
	glm::vec3 t0 = (lo - ray.origin) * ray.inverse, t1 = (hi - ray.origin) * ray.inverse;
	glm::vec3 enter = glm::min(t0, t1), leave = glm::max(t0, t1);
	axis = enter.x > enter.y ? (enter.x > enter.z ? 0 : 2) : (enter.y > enter.z ? 1 : 2);
	t = enter[axis];
	return t <= std::min(std::min(leave.x, leave.y), leave.z) && t >= tMin && t < tMax;
}

// The ray against everything in one cell with t in [tMin, hit.t). The floor, the ceiling and the pool's planes are
// infinite, so they count only between tEnter and tExit, while the ray is over the cell. Returns whether anything
// was met; then hit holds the nearest. With `shadow`, only what the GPU's shadow maps see: no water, no glass lilies.
bool TraceCell(const Scene &scene, const Cell &cell, glm::ivec2 c, const Ray &ray, float tMin, float tEnter,
	float tExit, bool shadow, Hit &hit) {
	const glm::vec3 &o = ray.origin, &d = ray.direction;
	const glm::vec2 corner = glm::vec2(c) * cellSize;
	const uint32_t f = cell.flags;
	bool found = false;
	auto take = [&](float t, glm::vec3 normal, int material) {
		hit.t = t;
		hit.normal = hit.faceNormal = normal;
		hit.material = material;
		hit.wetness = 0.0f;
		found = true;
	};
	auto over = [&](float t) { return t >= std::max(tMin, tEnter - edgeTolerance) && t <= tExit + edgeTolerance && t < hit.t; };

	if (f & solidBits) {
		for (const Solid &solid : solids) {
			if (!(f & solid.bit)) continue;
			glm::vec3 lo(corner.x + solid.lo.x, 0.0f, corner.y + solid.lo.y);
			glm::vec3 hi(corner.x + solid.hi.x, ceilingHeight, corner.y + solid.hi.y);
			float t;
			int axis;
			if (!EntersBox(ray, lo, hi, tMin, hit.t, t, axis)) continue;
			glm::vec3 normal(0.0f);
			normal[axis] = d[axis] > 0.0f ? -1.0f : 1.0f;
			take(t, normal, (axis == solid.across && (f & solid.mirrorBit)) ? (int)Mirror : (int)cell.wallMaterial);
		}
	}

	if (d.y > 0.0f) {
		float t = (ceilingHeight - o.y) / d.y;
		if (over(t)) {
			// The panel's place, as in world/chunk_mesh.cpp
			glm::vec2 q = glm::vec2(o.x, o.z) + glm::vec2(d.x, d.z) * t - corner;
			bool onPanel = (f & panel) && q.x >= 0.625f && q.x <= 1.875f && q.y >= 0.625f && q.y <= 1.25f;
			take(t, glm::vec3(0.0f, -1.0f, 0.0f), onPanel ? PanelDiffuser : CeilingTiles);
		}
	}
	if (!(f & pool)) {
		float t = -o.y / d.y;
		if (d.y < 0.0f && over(t)) {
			take(t, glm::vec3(0.0f, 1.0f, 0.0f), cell.puddle >= 0 ? (int)WetCarpet : (int)cell.floorMaterial);
			if (cell.puddle >= 0) {
				glm::vec3 q = o + d * t;
				hit.wetness = PuddleWetness(PuddleLocal(scene.puddles[cell.puddle], glm::vec2(q.x, q.z)));
			}
		}
	} else {
		float t = (-poolDepth - o.y) / d.y;
		if (d.y < 0.0f && over(t)) take(t, glm::vec3(0.0f, 1.0f, 0.0f), PoolTiles);
		t = (waterLevel - o.y) / d.y;
		if (!shadow && d.y != 0.0f && over(t)) take(t, glm::vec3(0.0f, 1.0f, 0.0f), Water);
		// The sides, where the next cell is not in the pool: from the pool's floor up to the floor round it
		auto side = [&](uint32_t bit, float t, glm::vec3 normal) {
			if (!(f & bit) || !over(t)) return;
			float y = o.y + d.y * t;
			if (y >= -poolDepth && y <= 0.0f) take(t, normal, PoolTiles);
		};
		if (d.x < 0.0f) side(poolWest, (corner.x - o.x) / d.x, glm::vec3(1.0f, 0.0f, 0.0f));
		if (d.x > 0.0f) side(poolEast, (corner.x + cellSize - o.x) / d.x, glm::vec3(-1.0f, 0.0f, 0.0f));
		if (d.z < 0.0f) side(poolNorth, (corner.y - o.z) / d.z, glm::vec3(0.0f, 0.0f, 1.0f));
		if (d.z > 0.0f) side(poolSouth, (corner.y + cellSize - o.z) / d.z, glm::vec3(0.0f, 0.0f, -1.0f));
	}

	// The props standing in the cell, each traced in its mesh's own space: the ray moved to where the prop stands and
	// turned back by its yaw, and what it meets turned the prop's way again
	for (int i = 0; i < cell.propCount && !scene.propMeshes.empty(); ++i) {
		const SceneProp &prop = scene.props[cell.firstProp + i];
		if (shadow && prop.kind == PropKind::GlassLily) continue;
		const TracedMesh &mesh = *scene.propMeshes[(int)prop.kind];
		const float cosYaw = prop.turn.x, sinYaw = prop.turn.y;
		auto toMesh = [&](glm::vec3 v) { return glm::vec3(cosYaw * v.x - sinYaw * v.z, v.y, sinYaw * v.x + cosYaw * v.z); };
		auto fromMesh = [&](glm::vec3 v) { return glm::vec3(cosYaw * v.x + sinYaw * v.z, v.y, -sinYaw * v.x + cosYaw * v.z); };
		const Ray local = MakeRay(toMesh(ray.origin - prop.position), toMesh(ray.direction));
		float t = hit.t;
		Bvh::Hit triangle;
		if (!mesh.bvh.intersect(local, tMin, t, triangle)) continue;
		const uint32_t *v = &mesh.indices[3 * triangle.triangle];
		const float w = 1.0f - triangle.u - triangle.v;
		const glm::vec3 a = mesh.positions[v[0]], b = mesh.positions[v[1]], e = mesh.positions[v[2]];
		take(t, fromMesh(glm::normalize(w * mesh.normals[v[0]] + triangle.u * mesh.normals[v[1]] + triangle.v * mesh.normals[v[2]])),
			mesh.materials[triangle.triangle]);
		hit.faceNormal = fromMesh(glm::normalize(glm::cross(b - a, e - a)));
		hit.uv = w * mesh.uvs[v[0]] + triangle.u * mesh.uvs[v[1]] + triangle.v * mesh.uvs[v[2]];
	}

	if (found) {
		hit.position = o + d * hit.t;
		hit.cell = c;
	}
	return found;
}

// Whether the ray meets a creature nearer than hit.t, and if so, make that the hit. A creature reaches into several
// cells, and is tested in each the ray passes through; but a hit beyond the haze does not count.
bool TraceCreature(const Scene &scene, const TracedMesh &mesh, const Ray &ray, float tMin, Hit &hit) {
	float t = hit.t;
	Bvh::Hit triangle;
	if (!mesh.bvh.intersect(ray, tMin, t, triangle)) return false;
	const glm::vec3 position = ray.origin + ray.direction * t;
	const glm::ivec2 at((int)std::floor(position.x / cellSize), (int)std::floor(position.z / cellSize));
	const Cell *c = scene.cellAt(at);
	if (c == NULL || (c->flags & missing)) return false;
	const uint32_t *v = &mesh.indices[3 * triangle.triangle];
	const float w = 1.0f - triangle.u - triangle.v;
	const glm::vec3 a = mesh.positions[v[0]], b = mesh.positions[v[1]], e = mesh.positions[v[2]];
	hit.t = t;
	hit.position = position;
	hit.normal = glm::normalize(w * mesh.normals[v[0]] + triangle.u * mesh.normals[v[1]] + triangle.v * mesh.normals[v[2]]);
	hit.faceNormal = glm::normalize(glm::cross(b - a, e - a));
	hit.material = mesh.materials[triangle.triangle];
	hit.wetness = 0.0f;
	hit.uv = w * mesh.uvs[v[0]] + triangle.u * mesh.uvs[v[1]] + triangle.v * mesh.uvs[v[2]];
	hit.cell = at;
	return true;
}

// Follow the ray through the grid, cell by cell in the order it passes over them (Amanatides and Woo 1987), until a
// cell holds something nearer than where the ray leaves it. A hit only a rounding error beyond a cell's edge is kept
// while the next cells are searched, so it is never lost.
bool Walk(const Scene &scene, const Ray &ray, float tMin, float tMax, bool shadow, Hit &hit) {
	++raysTraced;
	const glm::vec3 &o = ray.origin, &d = ray.direction;
	const glm::vec3 start = o + d * tMin;
	glm::ivec2 cell((int)std::floor(start.x / cellSize), (int)std::floor(start.z / cellSize));
	const glm::ivec2 step(d.x > 0.0f ? 1 : -1, d.z > 0.0f ? 1 : -1);
	// Where along the ray it crosses the next edge of constant x and the next of constant z, and how far apart such
	// edges are along it
	glm::vec2 tNext(infinity), tGap(infinity);
	if (d.x != 0.0f) {
		tNext.x = ((cell.x + (d.x > 0.0f ? 1 : 0)) * cellSize - o.x) / d.x;
		tGap.x = cellSize / std::fabs(d.x);
	}
	if (d.z != 0.0f) {
		tNext.y = ((cell.y + (d.z > 0.0f ? 1 : 0)) * cellSize - o.z) / d.z;
		tGap.y = cellSize / std::fabs(d.z);
	}

	hit.t = tMax;
	bool found = false;
	float tEnter = tMin;
	for (;;) {
		const Cell *c = scene.cellAt(cell);
		if (c == NULL || (c->flags & missing)) return found;    // into the haze, after anything already found
		const float tExit = std::min(tNext.x, tNext.y);
		if (TraceCell(scene, *c, cell, ray, tMin, tEnter, tExit, shadow, hit)) found = true;
		for (int i = 0; i < c->creatureCount && !shadow; ++i) {
			if (TraceCreature(scene, *scene.creatures[scene.creatureIndices[c->firstCreature + i]], ray, tMin, hit)) found = true;
		}
		if (hit.t <= tExit) return found;
		if (tNext.x < tNext.y) {
			cell.x += step.x;
			tEnter = tNext.x;
			tNext.x += tGap.x;
		} else {
			cell.y += step.y;
			tEnter = tNext.y;
			tNext.y += tGap.y;
		}
	}
}

}

uint64_t RaysTraced() {
	return raysTraced;
}

bool Trace(const Scene &scene, const Ray &ray, float tMin, float tMax, Hit &hit) {
	return Walk(scene, ray, tMin, tMax, false, hit);
}

bool Blocked(const Scene &scene, glm::vec3 from, glm::vec3 to) {
	glm::vec3 d = to - from;
	float length = glm::length(d);
	if (length < 1e-6f) return false;
	Hit hit;
	return Walk(scene, MakeRay(from, d / length), 0.0f, length, true, hit);
}

bool WallFree(const Scene &scene, glm::vec2 a, glm::vec2 b) {
	// A line for line copy of WallFree in shaders/lighting.frag, with the same limit of 8 edges
	auto wallsOf = [&](glm::ivec2 cell) {
		const Cell *c = scene.cellAt(cell);
		return c == NULL ? 0u : c->flags & (wallWest | wallNorth);
	};
	glm::ivec2 cell = glm::ivec2(glm::floor(a / cellSize));
	glm::ivec2 target = glm::ivec2(glm::floor(b / cellSize));
	glm::vec2 d = b - a;
	glm::ivec2 step(d.x > 0.0f ? 1 : -1, d.y > 0.0f ? 1 : -1);
	glm::vec2 nextEdge = (glm::vec2(cell) + glm::vec2(d.x > 0.0f ? 1.0f : 0.0f, d.y > 0.0f ? 1.0f : 0.0f)) * cellSize;
	glm::vec2 tNext(d.x != 0.0f ? (nextEdge.x - a.x) / d.x : 2.0f, d.y != 0.0f ? (nextEdge.y - a.y) / d.y : 2.0f);
	glm::vec2 tGap(d.x != 0.0f ? cellSize / std::fabs(d.x) : 2.0f, d.y != 0.0f ? cellSize / std::fabs(d.y) : 2.0f);
	for (int i = 0; i < 8 && cell != target; ++i) {
		if (tNext.x < tNext.y) {
			if (wallsOf(step.x > 0 ? cell + glm::ivec2(1, 0) : cell) & wallWest) return false;
			cell.x += step.x;
			tNext.x += tGap.x;
		} else {
			if (wallsOf(step.y > 0 ? cell + glm::ivec2(0, 1) : cell) & wallNorth) return false;
			cell.y += step.y;
			tNext.y += tGap.y;
		}
	}
	return true;
}

glm::vec2 SurfaceUV(const Hit &hit) {
	// Measured from the corner of the chunk that built the surface, which is the chunk of the cell it is in
	glm::ivec2 chunk((int)FloorDiv(hit.cell.x, chunkCells), (int)FloorDiv(hit.cell.y, chunkCells));
	glm::vec3 q = hit.position - glm::vec3(chunk.x, 0, chunk.y) * chunkSize;
	switch (hit.material) {
	case PanelDiffuser: {
		glm::vec2 inCell = glm::vec2(hit.position.x, hit.position.z) - glm::vec2(hit.cell) * cellSize;
		return glm::vec2((inCell.x - 0.625f) / 1.25f, (inCell.y - 0.625f) / 0.625f);
	}
	case WetCarpet: return glm::vec2(q.x, q.z) / materialRepeat[Carpet];
	case Mirror: case Water: case Glass: case Stem: return glm::vec2(0.0f);    // plain colours
	case Painted: case Glossy: case Glowing: case Creature: return hit.uv;    // the palette or the creature's texture
	default: break;
	}
	const float repeat = materialRepeat[hit.material];
	const glm::vec3 &n = hit.faceNormal;
	if (n.y > 0.5f) return glm::vec2(q.x, q.z) / repeat;
	if (n.y < -0.5f) return glm::vec2(-q.x, q.z) / repeat;
	float u = n.x > 0.5f ? -q.z : n.x < -0.5f ? q.z : n.z > 0.5f ? q.x : -q.x;
	return glm::vec2(u, ceilingHeight - q.y) / repeat;
}
