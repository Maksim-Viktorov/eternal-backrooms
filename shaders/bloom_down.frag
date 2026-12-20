#version 330 core

// One shrinking step of the bloom (Jimenez 2014): 13 taps around the pixel, each already the mean of 2 x 2 texels of
// the bigger picture through bilinear filtering, grouped into five overlapping boxes of 2 x 2 taps. The middle box
// counts half, the four corner boxes an eighth each. In the first step each box is also weighted by
// 1 / (1 + its brightness) (Karis 2013), so that a lone, very bright pixel cannot outweigh all its neighbours and make
// the glow flicker as it moves across the screen.

in vec2 screenUV;
out vec3 colour;

uniform sampler2D source;
uniform vec2 sourceTexel;    // the size of one of the source's texels, in UV
uniform bool firstLevel;

float Brightness(vec3 c) {
	return dot(c, vec3(0.2126, 0.7152, 0.0722));
}

void main() {
	vec2 t = sourceTexel;
	vec3 a = texture(source, screenUV + t * vec2(-2.0, 2.0)).rgb;
	vec3 b = texture(source, screenUV + t * vec2(0.0, 2.0)).rgb;
	vec3 c = texture(source, screenUV + t * vec2(2.0, 2.0)).rgb;
	vec3 d = texture(source, screenUV + t * vec2(-2.0, 0.0)).rgb;
	vec3 e = texture(source, screenUV).rgb;
	vec3 f = texture(source, screenUV + t * vec2(2.0, 0.0)).rgb;
	vec3 g = texture(source, screenUV + t * vec2(-2.0, -2.0)).rgb;
	vec3 h = texture(source, screenUV + t * vec2(0.0, -2.0)).rgb;
	vec3 i = texture(source, screenUV + t * vec2(2.0, -2.0)).rgb;
	vec3 j = texture(source, screenUV + t * vec2(-1.0, 1.0)).rgb;
	vec3 k = texture(source, screenUV + t * vec2(1.0, 1.0)).rgb;
	vec3 l = texture(source, screenUV + t * vec2(-1.0, -1.0)).rgb;
	vec3 m = texture(source, screenUV + t * vec2(1.0, -1.0)).rgb;

	vec3 boxes[5] = vec3[5]((j + k + l + m) * 0.25, (a + b + d + e) * 0.25, (b + c + e + f) * 0.25,
		(d + e + g + h) * 0.25, (e + f + h + i) * 0.25);
	const float weights[5] = float[5](0.5, 0.125, 0.125, 0.125, 0.125);
	vec3 sum = vec3(0.0);
	float total = 0.0;
	for (int n = 0; n < 5; ++n) {
		float w = weights[n] * (firstLevel ? 1.0 / (1.0 + Brightness(boxes[n])) : 1.0);
		sum += boxes[n] * w;
		total += w;
	}
	colour = sum / total;
}
