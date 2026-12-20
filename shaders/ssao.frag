#version 330 core

// Screen-space ambient occlusion (Mittring 2007), with its samples in a hemisphere around the surface's normal:
// sample points around the pixel's surface count as hidden where the depth buffer shows something in front of them.
// Drawn at half resolution: each pixel here stands for the top left pixel of a 2 x 2 block of the G-buffer.

in vec2 screenUV;
out vec2 result;    // how open the pixel is (1 open, 0 hidden), and its distance from the camera in metres

uniform sampler2D gDepth;
uniform sampler2D gNormal;
uniform sampler2D noise;               // 4 x 4 random directions, to turn the samples differently in each pixel
uniform mat4 projection;               // to turn depth-buffer values back into distances along the view
uniform mat4 viewProjection;
uniform mat4 inverseViewProjection;    // from the screen back to positions measured from the floating origin
uniform vec3 cameraPosition;
uniform vec3 kernel[16];               // sample points in the unit hemisphere around +z (see render/ambient_occlusion.cpp)

const float radius = 0.5;              // metres: how far around the surface something can hide it
const float bias = 0.03;               // metres: how far in front of a sample point a surface must be to hide it

// As in lighting.frag
vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec3 OctahedralDecode(vec2 e) {
	vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
	if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * SignNotZero(n.xy);
	return normalize(n);
}

// From a depth-buffer value back to the distance along the view, in metres (the inverse of the projection's depth)
float LinearDepth(float depth) {
	return projection[3][2] / (depth * 2.0 - 1.0 + projection[2][2]);
}

void main() {
	ivec2 pixel = ivec2(gl_FragCoord.xy) * 2;
	float depth = texelFetch(gDepth, pixel, 0).r;
	if (depth == 1.0) {
		result = vec2(1.0, 1.0e4);    // nothing was drawn here
		return;
	}
	vec2 uv = (vec2(pixel) + 0.5) / vec2(textureSize(gDepth, 0));
	vec4 p = inverseViewProjection * vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
	vec3 position = p.xyz / p.w;
	vec3 N = OctahedralDecode(texelFetch(gNormal, pixel, 0).xy);
	float pixelDepth = LinearDepth(depth);

	// A frame around the normal, turned about it by this pixel's random direction (Gram-Schmidt)
	vec3 random = texelFetch(noise, ivec2(gl_FragCoord.xy) & 3, 0).xyz;
	vec3 T = normalize(random - N * dot(random, N));
	mat3 frame = mat3(T, cross(N, T), N);

	float hidden = 0.0;
	for (int i = 0; i < 16; ++i) {
		vec4 clip = viewProjection * vec4(position + frame * kernel[i] * radius, 1.0);
		vec2 sampleUV = clip.xy / clip.w * 0.5 + 0.5;
		if (sampleUV != clamp(sampleUV, 0.0, 1.0)) continue;    // off the screen: nothing known there
		float surface = LinearDepth(texture(gDepth, sampleUV).r);
		// Only what is near the pixel's surface can hide it: a pillar far in front of a wall, in the picture, does not
		float near = smoothstep(0.0, 1.0, radius / abs(pixelDepth - surface));
		hidden += (surface <= clip.w - bias ? 1.0 : 0.0) * near;    // clip.w is the sample point's distance along the view
	}
	result = vec2(1.0 - hidden / 16.0, distance(position, cameraPosition));
}
