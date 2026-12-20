#version 330 core

// The specular layer over the lit picture, where it shows mirrors and wet floors: what the ray tracer saw in them
// (see rt/specular.h). The layer is coarser than the picture, its texels `layerScale` pixels wide and high, so each
// pixel takes it from the four texels around it, weighted by how near they are (bilinear), leaving out those that
// saw another kind of surface
// and favouring those that saw it at the same distance (a joint bilateral upsample, Kopf et al. 2007), as the
// ambient occlusion is read in lighting.frag. It is blended with glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA):
// out of (colour * w, w), w of the layer over 1 - w of the picture.

in vec2 screenUV;
out vec4 layerColour;

uniform sampler2D gNormal;
uniform sampler2D gEmission;
uniform sampler2D gDepth;
uniform sampler2D specularLayer;
uniform float layerScale;
uniform mat4 inverseViewProjection;
uniform vec3 cameraPosition;

const int mirror = 6, wetCarpet = 7;      // the Material list in world/chunk_mesh.h
const int mirrorClass = 1, wetClass = 4;  // the classes of rt/specular.h

vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec3 OctahedralDecode(vec2 e) {
	vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
	if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * SignNotZero(n.xy);
	return normalize(n);
}

void main() {
	float depth = texture(gDepth, screenUV).r;
	if (depth == 1.0) discard;
	int material = int(texture(gEmission, screenUV).a + 0.5);
	vec4 normalWetness = texture(gNormal, screenUV);
	bool wet = material == wetCarpet && normalWetness.w > 0.0;
	if (material != mirror && !wet) discard;

	vec4 p = inverseViewProjection * vec4(screenUV * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
	vec3 position = p.xyz / p.w;
	float toCamera = distance(position, cameraPosition);

	// A mirror shows only what it reflects. A wet floor is a film of water over the carpet: it reflects by Fresnel's
	// share for water (Schlick 1994), more at a grazing angle, and as much as it is wet.
	int wanted = wet ? wetClass : mirrorClass;
	float w = 1.0;
	if (wet) {
		vec3 N = OctahedralDecode(normalWetness.xy);
		vec3 V = normalize(cameraPosition - position);
		w = normalWetness.w * (0.02 + 0.98 * pow(1.0 - max(dot(N, V), 0.0), 5.0));
	}

	// Texel (i, j) stands for the pixel (s i, s j), at the layer's scale s, so this pixel lies at (x - 0.5) / s among
	// the texels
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
	if (weights == 0.0) discard;    // no texel saw this surface: the picture stays as it is
	layerColour = vec4(sum / weights * w, w);
}
