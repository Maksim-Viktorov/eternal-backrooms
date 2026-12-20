#version 330 core

// The probes view: every light probe as a little ball where it floats (see rt/probes.h), drawn instanced, one
// instance a probe. Instance i is the probe of grid cell (i mod 32, i / 32 mod 32) counted from the grid's corner,
// at the lower height for the first 1,024 and the upper for the rest.

layout(location = 0) in vec3 direction;    // a point of the unit sphere, which is also its normal

out vec3 normal;
flat out vec2 block;    // the corner of the probe's map in the atlas, in texels

uniform mat4 viewProjection;
uniform ivec2 probeCorner;        // the cell in the probes' grid's corner, as lighting.frag takes it
uniform ivec2 probeSlotOffset;    // where cell (0, 0) sits in the wrapped grid

const int probeGridSize = 32;
const float cellSize = 2.5;
const float radius = 0.12;        // metres

void main() {
	int level = gl_InstanceID / (probeGridSize * probeGridSize);
	int place = gl_InstanceID % (probeGridSize * probeGridSize);
	ivec2 cell = probeCorner + ivec2(place % probeGridSize, place / probeGridSize);
	ivec2 slot = (cell + probeSlotOffset) & (probeGridSize - 1);
	vec3 centre = vec3((float(cell.x) + 0.5) * cellSize, level == 0 ? 0.6 : 2.0, (float(cell.y) + 0.5) * cellSize);
	normal = direction;
	block = vec2(slot.x, level * probeGridSize + slot.y) * 8.0;
	gl_Position = viewProjection * vec4(centre + radius * direction, 1.0);
}
