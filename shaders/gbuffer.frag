#version 330 core

// The G-buffer pass: what each pixel's surface is, for the lighting pass to light.

in vec3 worldPosition;
in vec3 worldNormal;
in vec2 uv;
flat in float material;

layout(location = 0) out vec4 albedoOut;      // an sRGB target, so the colour keeps its precision in the darks
layout(location = 1) out vec4 normalOut;      // the normal (octahedral), roughness, metalness
layout(location = 2) out vec4 emissionOut;    // light the surface gives off itself (HDR), and the material

uniform sampler2DArray materials;    // one layer per material, sRGB, so the colours arrive linear
uniform sampler2D lightGrid;         // each cell's panel: how brightly it shines now (see render/light_grid.h)
uniform ivec2 gridCorner;            // the cell of the light grid's texel (0, 0)
uniform vec3 panelLight;             // the light a panel gives off at full brightness (colour times radiance)

const float cellSize = 2.5;
const int panelDiffuser = 3;         // the Material list in world/chunk_mesh.h

// How rough each material is (0 a mirror, 1 fully matt), in the order of the Material list in world/chunk_mesh.h:
// wallpaper, carpet, ceiling tiles, panel diffuser, concrete, pool tiles, mirror, puddle (the carpet under it),
// water, glass, stem
const float roughness[11] = float[11](0.7, 0.95, 0.9, 0.4, 0.8, 0.25, 0.12, 0.95, 0.05, 0.05, 0.6);

// Octahedral normal encoding (Cigolle et al. 2014): the unit sphere folded onto a square, two numbers per normal
vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec2 OctahedralEncode(vec3 n) {
	vec2 p = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
	return n.z <= 0.0 ? (1.0 - abs(p.yx)) * SignNotZero(p) : p;
}

void main() {
	int m = int(material + 0.5);
	albedoOut = vec4(texture(materials, vec3(uv, material)).rgb, 1.0);
	normalOut = vec4(OctahedralEncode(normalize(worldNormal)), roughness[m], 0.0);

	// A ceiling panel glows as brightly as its light shines, which the light grid has for the cell it is in
	vec3 emission = vec3(0.0);
	if (m == panelDiffuser) {
		ivec2 texel = ivec2(floor(worldPosition.xz / cellSize)) - gridCorner;
		emission = panelLight * texelFetch(lightGrid, texel, 0).r;
	}
	emissionOut = vec4(emission, material);
}
