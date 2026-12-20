#version 330 core

// The probes view: each point of a probe's ball shows the irradiance its map holds for the direction the point faces,
// as the light a white matt surface facing that way would send back (irradiance / pi). Probes not traced yet are left
// out.

in vec3 normal;
flat in vec2 block;
out vec4 hdrColour;

uniform sampler2D probeAtlas;

const float PI = 3.14159265;
const vec2 probeAtlasSize = vec2(256.0, 512.0);    // as in rt/probes.h

vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec2 OctahedralEncode(vec3 n) {
	vec2 e = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
	if (n.z < 0.0) e = (1.0 - abs(e.yx)) * SignNotZero(e);
	return e;
}

void main() {
	// As lighting.frag reads a map: past its border, bilinearly between its texels
	vec2 texel = block + 1.0 + (OctahedralEncode(normalize(normal)) * 0.5 + 0.5) * 6.0;
	vec4 e = textureLod(probeAtlas, texel / probeAtlasSize, 0.0);
	if (e.a == 0.0) discard;
	hdrColour = vec4(e.rgb / PI, 1.0);
}
