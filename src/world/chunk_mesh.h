#pragma once

#include <world/chunk.h>

#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

// A chunk's surfaces as one triangle mesh, so the whole chunk is a single draw call.

// The materials, one layer each in the texture array
enum Material { Wallpaper, Carpet, CeilingTiles, PanelDiffuser, Concrete, PoolTiles };
const int materialCount = 6;

struct WorldVertex {
	glm::vec3 position;    // metres from the chunk's corner
	glm::vec3 normal;
	glm::vec2 uv;          // texture coordinates: one unit is one repeat of the material's texture
	float material;        // the texture array layer
	glm::vec2 light;       // ceiling panels: how bright (0 for a dead one), and the flicker pattern (negative: steady)
};

struct ChunkMesh {
	std::vector<WorldVertex> vertices;
	std::vector<uint32_t> indices;    // two triangles per quad
};

ChunkMesh BuildChunkMesh(const ChunkLayout &layout);
