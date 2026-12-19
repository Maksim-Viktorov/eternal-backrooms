#version 330 core

// The G-buffer pass: what each pixel's surface is, for the lighting pass to light.

in vec3 worldNormal;
in vec2 uv;
flat in float material;
flat in vec2 panelLight;    // ceiling panels: how bright (0 for a dead one), and the flicker pattern (negative: steady)

layout(location = 0) out vec4 albedoOut;      // an sRGB target, so the colour keeps its precision in the darks
layout(location = 1) out vec4 normalOut;      // the normal (octahedral), roughness, metalness
layout(location = 2) out vec4 emissionOut;    // light the surface gives off itself (HDR), and the material

uniform sampler2DArray materials;    // one layer per material, sRGB, so the colours arrive linear
uniform float time;                  // seconds

const vec3 panelColour = vec3(1.0, 0.95, 0.80);    // a warm white fluorescent tube
const float panelRadiance = 8.0;

// Octahedral normal encoding (Cigolle et al. 2014): the unit sphere folded onto a square, two numbers per normal
vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec2 OctahedralEncode(vec3 n) {
	vec2 p = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
	return n.z <= 0.0 ? (1.0 - abs(p.yx)) * SignNotZero(p) : p;
}

// PCG hash (Jarzynski and Olano 2020): 32 random bits from 32 bits
uint Hash(uint v) {
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

float Random(uint v) {
	return float(Hash(v)) / 4294967295.0;
}

// A failing tube: in some two-second spells it stutters, blinking on and off 14 times a second.
// The pattern (0..1) makes every panel fail differently.
float Flicker(float pattern, float t) {
	uint panel = uint(pattern * 256.0);
	uint spell = uint(t / 2.0);
	if (Random(panel * 7919u + spell * 104729u) > 0.35) return 1.0;
	uint blink = uint(t * 14.0);
	return Random(panel * 15485863u + blink * 32452843u) < 0.5 ? 0.08 : 1.0;
}

void main() {
	albedoOut = vec4(texture(materials, vec3(uv, material)).rgb, 1.0);
	normalOut = vec4(OctahedralEncode(normalize(worldNormal)), 0.8, 0.0);
	vec3 emission = vec3(0.0);
	if (panelLight.x > 0.0) {
		float on = panelLight.y < 0.0 ? 1.0 : Flicker(panelLight.y, time);
		emission = panelColour * panelRadiance * on;
	}
	emissionOut = vec4(emission, material);
}
