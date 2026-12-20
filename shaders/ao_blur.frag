#version 330 core

// The blur after the ambient occlusion: the mean of the 4 x 4 pixels around this one, which is exactly one tile of the
// noise pattern, so the pattern averages out; but only of the pixels at about the same distance from the camera as
// this one, so that the occlusion of a near pillar does not spread onto the wall behind it.
// The mean is limited to 1 (open) only here, as GTAO's single pixels may be above 1 (see gtao.frag).

in vec2 screenUV;
out vec2 result;    // as the input: how open the pixel is, and its distance from the camera

uniform sampler2D raw;

void main() {
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	ivec2 last = textureSize(raw, 0) - 1;
	vec2 centre = texelFetch(raw, pixel, 0).rg;
	float sum = 0.0, weights = 0.0;
	for (int y = -2; y < 2; ++y) {
		for (int x = -2; x < 2; ++x) {
			vec2 s = texelFetch(raw, clamp(pixel + ivec2(x, y), ivec2(0), last), 0).rg;
			// Full weight at the same distance, none beyond 5% of the distance (plus 10 cm) nearer or further
			float w = max(0.0, 1.0 - abs(s.g - centre.g) / (0.05 * centre.g + 0.1));
			sum += s.r * w;
			weights += w;
		}
	}
	result = vec2(min(sum / weights, 1.0), centre.g);    // weights >= 1: the pixel itself is among the 16
}
