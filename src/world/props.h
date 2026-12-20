#pragma once

#include <world/chunk_mesh.h>

#include <cstdint>

// The meshes of the things that stand in the maze (the props listed in each chunk's layout), made in code.
// Each is measured in metres from the point on the floor where the prop stands.

// A prop's mesh: its opaque triangles first, then its see-through ones, which the renderer draws after the lighting
struct PropMesh {
	ChunkMesh mesh;
	uint32_t opaqueIndices = 0;    // how many of mesh.indices belong to opaque triangles
};

// A glass lily: a thin green stem, 0.8 m tall, holding a bud of solid glass with five lobes like closed petals,
// from 0.7 m to 1 m above the floor. The glass is closed all round, so a ray that goes in also comes out.
PropMesh MakeGlassLily();

// The lily's footprint is within this many metres of where it stands
const float glassLilyRadius = 0.16f;
