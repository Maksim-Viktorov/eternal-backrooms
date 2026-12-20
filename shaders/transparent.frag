#version 330 core

// The see-through surfaces, water and the lilies' glass, drawn over the lit picture once it is lit, each pixel tested
// against the G-buffer's depth (see render/renderer.cpp). With the ray tracer on, a pixel shows the specular layer,
// which holds both what the surface reflects and what is seen through it (see rt/specular.h), read as in
// specular_blend.frag. Without it, or where the layer saw something else, the surface is a plain pane: a little
// reflected light over what is behind it, which it dims and tints. Blended with glBlendFunc(GL_ONE, GL_SRC1_COLOR),
// dual-source blending: the picture behind is multiplied by the second output, and the first output is added.

in vec3 worldPosition;
in vec3 worldNormal;
in vec2 uv;
flat in float material;

layout(location = 0, index = 0) out vec4 added;
layout(location = 0, index = 1) out vec4 kept;

uniform sampler2D specularLayer;
uniform float layerScale;      // pixels along each side of a texel of the layer
uniform bool specularDrawn;    // whether the layer was traced this frame
uniform vec3 cameraPosition;

const int glass = 9;                          // the Material list in world/chunk_mesh.h (the rest is water)
const int glassClass = 2, waterClass = 3;     // the classes of rt/specular.h
const vec3 reflectedLight = vec3(0.3, 0.27, 0.22);    // roughly what a pane reflects: the lit ceiling
// What is behind is tinted as by the ray tracer's absorption (rt/specular.cpp): through about 0.2 m of glass,
// or 0.45 m of water down to the pool's floor and back up
const vec3 glassTint = vec3(0.84, 0.95, 0.91), waterTint = vec3(0.67, 0.92, 0.95);

void main() {
	bool isGlass = int(material + 0.5) == glass;
	float toCamera = distance(worldPosition, cameraPosition);

	if (specularDrawn) {
		// The four texels around this pixel that saw this kind of surface, by nearness and by distance (as in
		// specular_blend.frag)
		int wanted = isGlass ? glassClass : waterClass;
		vec2 q = (gl_FragCoord.xy - 0.5) / layerScale;
		ivec2 base = ivec2(floor(q));
		vec2 f = q - vec2(base);
		ivec2 last = textureSize(specularLayer, 0) - 1;
		vec3 sum = vec3(0.0);
		float weights = 0.0;
		for (int i = 0; i < 4; ++i) {
			ivec2 offset = ivec2(i & 1, i >> 1);
			vec4 s = texelFetch(specularLayer, clamp(base + offset, ivec2(0), last), 0);
			float kind = floor(s.a / 1000.0);
			if (int(kind) != wanted) continue;
			float distanceThere = s.a - kind * 1000.0;
			vec2 bilinear = mix(1.0 - f, f, vec2(offset));
			float weight = bilinear.x * bilinear.y * max(1.0e-3, 1.0 - abs(distanceThere - toCamera) / (0.05 * toCamera + 0.1));
			sum += s.rgb * weight;
			weights += weight;
		}
		if (weights > 0.0) {
			added = vec4(sum / weights, 0.0);    // the layer has everything: what is behind is replaced
			kept = vec4(0.0);
			return;
		}
	}

	// A plain pane, reflecting by Fresnel's share (Schlick 1994), seen from either side
	vec3 N = normalize(worldNormal);
	vec3 V = normalize(cameraPosition - worldPosition);
	float F0 = isGlass ? 0.04 : 0.02;
	float F = F0 + (1.0 - F0) * pow(1.0 - abs(dot(N, V)), 5.0);
	added = vec4(F * reflectedLight, 0.0);
	kept = vec4((1.0 - F) * (isGlass ? glassTint : waterTint), 0.0);
}
