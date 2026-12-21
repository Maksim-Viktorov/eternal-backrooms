#pragma once

#include <anim/model.h>
#include <rt/bvh.h>
#include <world/chunk.h>
#include <world/props.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

// What the ray tracer sees of the maze in one frame: a copy of everything near the camera, taken by the main thread,
// so that the worker threads can trace it while the main thread moves on and the world loads and frees chunks
// (a snapshot). Positions are measured from the floating origin, like everything the GPU sees.
//
// The maze is kept as a grid of cells, the same 64 x 64 cells around the camera as the light grid's
// (render/light_grid.h). Each cell knows its own walls, the posts and pillars at its corners, and so on: everything
// within the cell's square, so a ray only needs the cells it passes through.

class ProbeField;

// A prop's mesh as the ray tracer needs it: a BVH over its triangles, and what each triangle and corner is
struct TracedMesh {
	Bvh bvh;
	std::vector<glm::vec3> positions;  // one per vertex
	std::vector<glm::vec3> normals;    // one per vertex
	std::vector<glm::vec2> uvs;        // one per vertex
	std::vector<uint32_t> indices;     // three per triangle
	std::vector<uint8_t> materials;    // one per triangle

	TracedMesh() = default;
	explicit TracedMesh(const PropMesh &prop);
};

// A skinned mesh as the ray tracer needs it: its vertices in the bind pose, with their joints and weights, and a BVH
// built over them once, which each pose only refits (Bvh::refit)
class TracedSkin {
public:
	TracedSkin(const std::vector<SkinnedVertex> &vertices, const std::vector<uint32_t> &indices);

	// The mesh in a pose, measured from the origin: skinned on the CPU as shaders/skinned.vert skins it on the GPU
	std::shared_ptr<const TracedMesh> pose(const glm::mat4 &model, const std::vector<glm::mat4> &skinning, int material) const;

private:
	std::vector<SkinnedVertex> vertices_;
	TracedMesh bind_;    // in the bind pose
};

// A traced mesh for every kind of prop, in the order of PropKind
std::vector<std::shared_ptr<const TracedMesh>> MakePropMeshes();

// One cell of the grid. The bits of `flags`:
namespace CellBits {
	const uint32_t wallWest = 1u << 0, wallEast = 1u << 1, wallNorth = 1u << 2, wallSouth = 1u << 3;    // walls on its edges
	const uint32_t mirrorWest = 1u << 4, mirrorEast = 1u << 5, mirrorNorth = 1u << 6, mirrorSouth = 1u << 7;    // facing in
	const uint32_t postNorthWest = 1u << 8, postNorthEast = 1u << 9, postSouthWest = 1u << 10, postSouthEast = 1u << 11;
	const uint32_t pillarNorthWest = 1u << 12, pillarNorthEast = 1u << 13, pillarSouthWest = 1u << 14, pillarSouthEast = 1u << 15;
	const uint32_t pool = 1u << 16;
	const uint32_t poolWest = 1u << 17, poolEast = 1u << 18, poolNorth = 1u << 19, poolSouth = 1u << 20;    // a pool's sides
	const uint32_t panel = 1u << 21;        // a ceiling panel, lit or not
	const uint32_t shadowMap = 1u << 22;    // its panel has a shadow map on the GPU, so its shadows are traced in full
	const uint32_t missing = 1u << 23;      // its chunk is not loaded: the GPU draws nothing there
}

struct Cell {
	uint32_t flags = CellBits::missing;
	uint8_t floorMaterial = 0, wallMaterial = 0;
	int16_t puddle = -1;       // index into Scene::puddles, or -1
	uint16_t firstProp = 0;    // the props standing in the cell: Scene::props[firstProp, firstProp + propCount)
	uint16_t propCount = 0;
	uint16_t firstCreature = 0;    // the creatures reaching into the cell: Scene::creatures[Scene::creatureIndices[i]]
	uint8_t creatureCount = 0;     // for i in [firstCreature, firstCreature + creatureCount)
	float brightness = 0.0f;   // how brightly its panel shines this frame
	float bounce = 0.0f;       // the light grid's average brightness around it, for the bounced light
};

struct SceneProp {
	PropKind kind;
	glm::vec3 position;    // where it stands, measured from the origin
	glm::vec2 turn;        // (cos, sin) of its yaw: its mesh's +z turned towards (sin, cos)
};

class Scene {
public:
	static const int size = 64;    // cells along x and along z, as in render/light_grid.h

	glm::ivec2 corner = glm::ivec2(0);    // the cell of cells[0], counted from the origin chunk's corner
	glm::i64vec2 originCell = glm::i64vec2(0);    // the origin chunk's corner, counted in cells from chunk (0, 0)'s
	std::vector<Cell> cells;              // size * size, row by row
	std::vector<Puddle> puddles;          // their centres measured from the origin
	std::vector<SceneProp> props;         // sorted by cell
	std::vector<std::shared_ptr<const TracedMesh>> propMeshes;    // one for each PropKind (MakePropMeshes)
	// The creatures as they stand this frame (TracedSkin::pose), set with setCreatures, and the cells each reaches
	// into. They cast no shadows, as on the GPU, where only the flashlight's shadow map holds them.
	std::vector<std::shared_ptr<const TracedMesh>> creatures;
	std::vector<uint16_t> creatureIndices;

	// The lights, as the renderer sets them (see render/renderer.cpp)
	glm::vec3 panelLight = glm::vec3(0.0f);       // a panel's radiance at full brightness
	glm::vec3 bounceLight = glm::vec3(0.0f);      // irradiance from bounced light where all panels are on
	const ProbeField *probes = NULL;              // the bounced light ray traced (rt/probes.h); without them,
	                                              // bounceLight shared out as the light grid says
	glm::vec3 flashlightLight = glm::vec3(0.0f);  // its intensity; 0 when it is off
	glm::vec3 flashlightPosition = glm::vec3(0.0f), flashlightDirection = glm::vec3(0.0f, 0.0f, -1.0f);

	// The camera this frame
	glm::vec3 cameraPosition = glm::vec3(0.0f);
	glm::mat4 viewProjection = glm::mat4(1.0f), inverseViewProjection = glm::mat4(1.0f);

	// The cell at `cell` (counted from the origin chunk's corner), or NULL outside the grid
	const Cell *cellAt(glm::ivec2 cell) const {
		glm::ivec2 i = cell - corner;
		if (i.x < 0 || i.y < 0 || i.x >= size || i.y >= size) return NULL;
		return &cells[i.y * size + i.x];
	}

	// Fill the grid around corner + size / 2 from the chunks' layouts. layoutAt gives the layout of a chunk
	// (counted from the origin chunk), or NULL if it is not loaded. lightTexels, if not NULL, are the light grid's
	// texels for the same cells (render/light_grid.h): each panel's brightness, whether it has a shadow map, and the
	// bounced light. Without them every panel that works shines fully, and there is no bounced light. It takes away
	// the last frame's creatures.
	void build(glm::ivec2 corner, const std::function<const ChunkLayout *(glm::ivec2 chunk)> &layoutAt,
		const glm::vec4 *lightTexels);

	// Put the creatures into the grid, each into every cell its box reaches into (after build)
	void setCreatures(const std::vector<std::shared_ptr<const TracedMesh>> &posed);
};
