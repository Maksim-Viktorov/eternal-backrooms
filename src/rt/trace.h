#pragma once

#include <rt/bvh.h>
#include <rt/scene.h>

#include <glm/glm.hpp>

#include <cstdint>

// Tracing rays through the maze. The maze needs no BVH: a ray walks the grid of cells, one cell at a time, in the order
// it passes through them (Amanatides and Woo 1987), and tests only what stands in each cell. As the cells are visited
// nearest first, the first cell with a hit inside it holds the nearest hit, and the walk stops there. Props have BVHs
// of their own (rt/bvh.h).

// What a ray met
struct Hit {
	float t;
	glm::vec3 position;    // measured from the origin
	glm::vec3 normal;      // the surface's outward normal, whichever side the ray came from (smooth on props)
	glm::vec3 faceNormal;  // the outward normal of the flat triangle or face that was hit, for telling inside from outside
	int material;          // in the Material list of world/chunk_mesh.h
	float wetness;         // how wet a puddle is there, 0 to 1
	glm::vec2 uv;          // the texture coordinates of a prop's mesh there (on the maze's own surfaces, see SurfaceUV)
	glm::ivec2 cell;       // the cell the point is in
};

// The nearest surface the ray meets with t in [tMin, tMax). False if there is none before tMax, or the ray leaves the
// grid or enters a chunk that is not loaded first: then it only sees the haze, as the GPU would.
bool Trace(const Scene &scene, const Ray &ray, float tMin, float tMax, Hit &hit);

// Whether a wall, post, pillar, pool side, prop or the floor stands between two points: the shadow rays, which see
// what the GPU's shadow maps see (the chunks' meshes, props included; glass lilies and water cast no shadows)
bool Blocked(const Scene &scene, glm::vec3 from, glm::vec3 to);

// Whether the straight path from a to b, seen from above, crosses no wall: exactly as WallFree in
// shaders/lighting.frag, which lights a pixel by the panels that have no shadow map
bool WallFree(const Scene &scene, glm::vec2 a, glm::vec2 b);

// How many rays this thread has traced so far, with Trace and Blocked, for counting rays per second
uint64_t RaysTraced();

// The texture coordinates of a hit point, as the chunk's mesh gives them (world/chunk_mesh.cpp). For wet carpet,
// those of the carpet underneath.
glm::vec2 SurfaceUV(const Hit &hit);
