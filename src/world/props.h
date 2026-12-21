#pragma once

#include <world/chunk_mesh.h>
#include <world/collision.h>

#include <cstdint>

// The meshes of the things that stand in the maze (the props listed in each chunk's layout), made in code.
// Each is measured in metres from the point on the floor where the prop stands, its front facing +z.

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

// The flat colours of the other props and the plants, from a palette: the Painted, Glossy and Glowing materials'
// textures are the palette, 8 x 4 squares of colour, and each vertex's texture coordinates are the middle of its
// colour's square
enum Paint : uint8_t {
	OffWhite, OfficeGrey, Charcoal, Beige, Cardboard, Wood, SafetyYellow, TrafficOrange,
	SignalRed, WaterBlue, BucketBlue, ScreenBlue, Steel, BlackPlastic, GlowCyan, GlowWarm,
	LeafGreen, PetalViolet,
	paintCount
};
const int paletteColumns = 8, paletteRows = 4;
glm::vec3 PaintColour(Paint paint);    // sRGB, channels in 0..1
glm::vec2 PaintUV(Paint paint);        // the middle of its square in the palette

// The mesh of any kind of prop (the lily's is MakeGlassLily's; the living plants' are empty), made once and kept
const PropMesh &PropMeshOf(PropKind kind);

// The rectangle a prop stands on, in metres from where it stands, before it is turned
Rect PropFootprint(PropKind kind);

// The rectangle along x and z that a prop covers where it stands, turned (in metres from its chunk's corner)
Rect PropBounds(const Prop &prop);

// Whether a prop stands with its back (its footprint's -z edge) to a wall, as a desk does, or in a corner of its cell,
// as a chair does
bool StandsAgainstWall(PropKind kind);
