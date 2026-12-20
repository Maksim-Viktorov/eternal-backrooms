#version 330 core

// Ground-truth ambient occlusion (GTAO, Jimenez et al. 2016). Instead of testing points scattered in a hemisphere, as
// ssao.frag does, it looks along a few lines across the screen through the pixel. Each line cuts a slice out of the
// view; in it, the depth buffer gives the highest horizon on each side of the pixel within the radius, and the light
// arriving between the two horizons, weighted by its cosine with the normal, is integrated exactly. Averaged over the
// slices, turned differently in each pixel of a 4 x 4 tile, this closely matches ray-traced ambient occlusion.
// Drawn at half resolution, like ssao.frag, and in view space: x right, y up, the camera looking down -z.

in vec2 screenUV;
out vec2 result;    // how open the pixel is (1 open, 0 hidden; see the end), and its distance from the camera in metres

uniform sampler2D gDepth;     // read with bilinear filtering (see ViewPosition)
uniform sampler2D gNormal;
uniform mat4 projection;      // to turn depth-buffer values back into view-space positions
uniform mat3 viewRotation;    // turns directions from world space into view space

const float radius = 0.5;     // metres, as in ssao.frag: how far around the surface something can hide it
const int sliceCount = 2;
const int stepCount = 6;      // samples on each side of the pixel in each slice
const float PI = 3.14159265, HALF_PI = 1.57079633;

// Samples fade out from 38.5% of the radius to the radius itself, as in Intel's XeGTAO, so that what moves in and out
// of the radius does not pop
const float falloffRange = 0.615 * radius;
const float falloffMul = -1.0 / falloffRange, falloffAdd = (radius - falloffRange) / falloffRange + 1.0;

// The 4 x 4 Bayer matrix: the numbers 0 to 15, spread evenly over the tile that the blur averages
const int bayer[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);

// As in lighting.frag
vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec3 OctahedralDecode(vec2 e) {
	vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
	if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * SignNotZero(n.xy);
	return normalize(n);
}

// As in ssao.frag: from a depth-buffer value back to the distance along the view, in metres
float LinearDepth(float depth) {
	return projection[3][2] / (depth * 2.0 - 1.0 + projection[2][2]);
}

// The view-space position of the surface seen at uv on the screen. Between pixel centres the depth is interpolated:
// across a flat surface the depth-buffer value changes linearly on the screen (it is linear in 1 / distance), so this
// finds the surface exactly where the slice's line crosses it. Rounding to the nearest pixel instead would move the
// samples off the slice, where the surface's own plane looks higher than the horizon and seems to hide the pixel.
vec3 ViewPosition(vec2 uv) {
	vec2 ndc = uv * 2.0 - 1.0;
	return vec3(ndc.x / projection[0][0], ndc.y / projection[1][1], -1.0) * LinearDepth(texture(gDepth, uv).r);
}

// The cosine of the angle from V up to the surface at uv, seen from P; faded towards low, the cosine of the lowest
// horizon, with distance. Off the screen nothing is known, so it hides nothing there.
float HorizonCos(vec2 uv, vec3 P, vec3 V, float low) {
	if (uv != clamp(uv, 0.0, 1.0)) return low;
	vec3 delta = ViewPosition(uv) - P;
	float d = length(delta);
	return mix(low, dot(delta, V) / max(d, 1e-6), clamp(d * falloffMul + falloffAdd, 0.0, 1.0));
}

void main() {
	ivec2 pixel = ivec2(gl_FragCoord.xy) * 2;
	if (texelFetch(gDepth, pixel, 0).r == 1.0) {
		result = vec2(1.0, 1.0e4);    // nothing was drawn here
		return;
	}
	vec2 size = vec2(textureSize(gDepth, 0));
	vec2 uv = (vec2(pixel) + 0.5) / size;
	vec3 P = ViewPosition(uv);
	vec3 V = normalize(-P);
	vec3 N = normalize(viewRotation * OctahedralDecode(texelFetch(gNormal, pixel, 0).xy));

	// The radius on the screen, in G-buffer pixels; pixels are square, so the same across and up
	float radiusPixels = radius * projection[1][1] * 0.5 * size.y / -P.z;

	// A frame around V, roughly the screen's right and up, to turn the slices about V evenly: the integral is over the
	// angle about V, and evenly spaced lines on the screen are not evenly spaced about V away from the middle of the view
	vec3 T = normalize(cross(vec3(0.0, 1.0, 0.0), V)), B = cross(V, T);

	ivec2 tile = ivec2(gl_FragCoord.xy) & 3;
	float sliceNoise = (float(bayer[tile.x + 4 * tile.y]) + 0.5) / 16.0;
	float stepNoise = (float(bayer[tile.y + 4 * tile.x]) + 0.5) / 16.0;

	float visibility = 0.0;
	for (int slice = 0; slice < sliceCount; ++slice) {
		// The slice's plane holds V and orthoDirection, at right angles to V. Angles in it are measured from V, positive
		// towards orthoDirection; n is the angle of the normal, projected into the plane.
		float phi = (float(slice) + sliceNoise) * PI / float(sliceCount);
		vec3 orthoDirection = cos(phi) * T + sin(phi) * B;
		vec3 axis = cross(orthoDirection, V);    // the plane's normal

		// The plane's line on the screen: the way P + t orthoDirection moves on the screen as t grows from 0
		vec2 omega = normalize(orthoDirection.xy * -P.z + P.xy * orthoDirection.z);
		vec3 projectedNormal = N - axis * dot(N, axis);
		float projectedLength = length(projectedNormal);
		float cosN = clamp(dot(projectedNormal, V) / max(projectedLength, 1e-4), 0.0, 1.0);
		float n = sign(dot(orthoDirection, projectedNormal)) * acos(cosN);

		// The highest horizon on each side, as a cosine; at the lowest, the edge of the hemisphere around the normal.
		// More samples near the pixel, where what hides it matters most; none within 1.3 pixels, where it would see itself.
		float low0 = cos(n + HALF_PI), low1 = cos(n - HALF_PI);
		float horizonCos0 = low0, horizonCos1 = low1;
		for (int i = 0; i < stepCount; ++i) {
			float s = (float(i) + stepNoise) / float(stepCount);
			vec2 offset = omega * (s * s * radiusPixels + 1.3) / size;
			horizonCos0 = max(horizonCos0, HorizonCos(uv + offset, P, V, low0));
			horizonCos1 = max(horizonCos1, HorizonCos(uv - offset, P, V, low1));
		}

		// The horizons' angles, kept within the hemisphere around the normal, and the cosine-weighted light that
		// arrives between them, integrated exactly (the paper's equation 10)
		float h0 = n + max(-acos(horizonCos1) - n, -HALF_PI);
		float h1 = n + min(acos(horizonCos0) - n, HALF_PI);
		float arc0 = (cosN + 2.0 * h0 * sin(n) - cos(2.0 * h0 - n)) / 4.0;
		float arc1 = (cosN + 2.0 * h1 * sin(n) - cos(2.0 * h1 - n)) / 4.0;
		visibility += projectedLength * (arc0 + arc1);
	}
	// Not limited to 1 here: a slice through a normal that leans away from V gives more than 1, others less, and only
	// their mean over the blur's 16 turns of the slices comes to 1 on an open surface. ao_blur.frag limits it.
	result = vec2(visibility / float(sliceCount), length(P));
}
