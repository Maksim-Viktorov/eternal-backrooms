#version 330 core

// The G-buffer pass: what each pixel's surface is, for the lighting pass to light.

in vec3 worldPosition;
in vec3 worldNormal;
in vec2 uv;
flat in float material;

layout(location = 0) out vec4 albedoOut;      // an sRGB target, so the colour keeps its precision in the darks
layout(location = 1) out vec4 normalOut;      // the normal (octahedral), roughness, how wet the surface is
layout(location = 2) out vec4 emissionOut;    // light the surface gives off itself (HDR), and the material

uniform sampler2DArray materials;    // one layer per material, sRGB, so the colours arrive linear
uniform sampler2D lightGrid;         // each cell's panel: how brightly it shines now (see render/light_grid.h)
uniform ivec2 gridCorner;            // the cell of the light grid's texel (0, 0)
uniform vec3 panelLight;             // the light a panel gives off at full brightness (colour times radiance)

const float cellSize = 2.5;
const int carpet = 1, panelDiffuser = 3, wetCarpet = 7, glowing = 14;    // the Material list in world/chunk_mesh.h
const float carpetRepeat = 2.5;      // metres of floor that the carpet's texture covers once

// How rough each material is (0 a mirror, 1 fully matt), in the order of the Material list in world/chunk_mesh.h:
// wallpaper, carpet, ceiling tiles, panel diffuser, concrete, pool tiles, mirror, wet carpet (the carpet's),
// water, glass, stem, creature, painted, glossy, glowing
const float roughness[15] = float[15](0.7, 0.95, 0.9, 0.4, 0.8, 0.25, 0.12, 0.95, 0.05, 0.05, 0.6, 0.55, 0.75, 0.3, 0.5);
const float glowRadiance = 3.0;      // a Glowing surface gives off its colour times this

// Octahedral normal encoding (Cigolle et al. 2014): the unit sphere folded onto a square, two numbers per normal
vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec2 OctahedralEncode(vec3 n) {
	vec2 p = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
	return n.z <= 0.0 ? (1.0 - abs(p.yx)) * SignNotZero(p) : p;
}

// How wet a puddle is, from its own coordinates: as PuddleWetness in world/chunk.cpp
float PuddleWetness(vec2 local) {
	float r = length(local);
	if (r < 1e-4) return 1.0;
	float a = atan(local.y, local.x);
	float edge = 0.78 + 0.09 * sin(3.0 * a + 1.3) + 0.06 * sin(5.0 * a + 0.4) + 0.04 * sin(8.0 * a + 2.1);
	return clamp((edge - r) * 6.0, 0.0, 1.0);
}

void main() {
	int m = int(material + 0.5);
	vec3 albedo;
	float wetness = 0.0;
	if (m == wetCarpet) {
		// The carpet, darkened where it is wet. Its texture repeats every 2.5 m, so whole chunks (40 m) away from
		// the origin it lines up with the carpet around it.
		wetness = PuddleWetness(uv);
		albedo = texture(materials, vec3(worldPosition.xz / carpetRepeat, carpet)).rgb * (1.0 - 0.45 * wetness);
	} else {
		albedo = texture(materials, vec3(uv, material)).rgb;
	}
	albedoOut = vec4(albedo, 1.0);
	normalOut = vec4(OctahedralEncode(normalize(worldNormal)), roughness[m], wetness);

	// A ceiling panel glows as brightly as its light shines, which the light grid has for the cell it is in
	vec3 emission = vec3(0.0);
	if (m == panelDiffuser) {
		ivec2 texel = ivec2(floor(worldPosition.xz / cellSize)) - gridCorner;
		emission = panelLight * texelFetch(lightGrid, texel, 0).r;
	} else if (m == glowing) {
		emission = glowRadiance * albedo;
	}
	emissionOut = vec4(emission, material);
}
