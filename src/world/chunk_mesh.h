#pragma once

#include <world/chunk.h>

#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

// A chunk's surfaces as one triangle mesh, so the whole chunk is a single draw call.

// The materials, one layer each in the texture array.
// Mirror and WetCarpet (carpet with a puddle on it) are reflective, Water and Glass are see-through, and Stem is the
// stem of a glass lily; what the ray tracer adds to each is described in src/rt/. Creature is the monster's skin
// (src/creatures/), from its model's texture.
enum Material { Wallpaper, Carpet, CeilingTiles, PanelDiffuser, Concrete, PoolTiles, Mirror, WetCarpet, Water, Glass, Stem, Creature };
const int materialCount = 12;

// How many metres one repeat of each material's texture covers on walls, floors and ceilings
extern const float materialRepeat[materialCount];

// What each zone's walls and floors are made of
struct ZoneLook {
	Material walls, floor;
};
ZoneLook LookOf(Zone zone);

struct WorldVertex {
	glm::vec3 position;    // metres from the chunk's corner
	glm::vec3 normal;
	glm::vec2 uv;          // texture coordinates: one unit is one repeat of the material's texture
	float material;        // the texture array layer
};

struct ChunkMesh {
	std::vector<WorldVertex> vertices;
	std::vector<uint32_t> indices;    // two triangles per quad
};

ChunkMesh BuildChunkMesh(const ChunkLayout &layout);
