#version 330 core

// FXAA (Lottes 2009): smooths jagged edges in the finished picture, with no extra samples while drawing. The four
// diagonal neighbours tell which way the brightness changes; across an edge it changes, along it it does not. The
// pixel is then blurred along the edge, with two or four bilinear taps; if the four-tap blur strays outside the
// brightness range of the neighbourhood it crossed another edge, and the two-tap one is used instead.
// It works on the tone-mapped picture, with gamma, where brightness steps look as large as they are.
// Then a little film grain is added, a new pattern every frame: after FXAA, so that it is not smoothed away.

in vec2 screenUV;
out vec3 finalColour;

uniform sampler2D picture;    // tone mapped, read with linear filtering
uniform vec2 pixel;           // the size of one pixel, in UV
uniform uint frame;           // counts the frames drawn, for the grain
uniform float brightness;     // 1 normally, 0 for black

const float reduceMin = 1.0 / 128.0;    // keeps the step along the edge finite where the neighbours are dark
const float reduceMul = 1.0 / 8.0;
const float spanMax = 8.0;              // the farthest the blur reaches along an edge, in pixels
const float grainStrength = 0.03;       // the grain moves each pixel by up to 1.5% of full brightness

// The PCG hash: of the GPU hashes compared by Jarzynski and Olano (2020), the best for its cost
uint Pcg(uint v) {
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

float Luma(vec3 c) {
	return dot(c, vec3(0.299, 0.587, 0.114));
}

void main() {
	// The neighbours, named as in the paper, where y grows downwards: "north-west" is (-1, -1)
	float lumaNW = Luma(texture(picture, screenUV + vec2(-1.0, -1.0) * pixel).rgb);
	float lumaNE = Luma(texture(picture, screenUV + vec2(1.0, -1.0) * pixel).rgb);
	float lumaSW = Luma(texture(picture, screenUV + vec2(-1.0, 1.0) * pixel).rgb);
	float lumaSE = Luma(texture(picture, screenUV + vec2(1.0, 1.0) * pixel).rgb);
	vec3 rgbM = texture(picture, screenUV).rgb;
	float lumaM = Luma(rgbM);
	float lumaMin = min(lumaM, min(min(lumaNW, lumaNE), min(lumaSW, lumaSE)));
	float lumaMax = max(lumaM, max(max(lumaNW, lumaNE), max(lumaSW, lumaSE)));

	// Along the edge: at right angles to the way the brightness changes
	vec2 dir = vec2((lumaSW + lumaSE) - (lumaNW + lumaNE), (lumaNW + lumaSW) - (lumaNE + lumaSE));
	float dirReduce = max((lumaNW + lumaNE + lumaSW + lumaSE) * 0.25 * reduceMul, reduceMin);
	float scale = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
	dir = clamp(dir * scale, vec2(-spanMax), vec2(spanMax)) * pixel;

	vec3 rgbA = 0.5 * (texture(picture, screenUV + dir * (1.0 / 3.0 - 0.5)).rgb
		+ texture(picture, screenUV + dir * (2.0 / 3.0 - 0.5)).rgb);
	vec3 rgbB = rgbA * 0.5 + 0.25 * (texture(picture, screenUV - dir * 0.5).rgb + texture(picture, screenUV + dir * 0.5).rgb);
	float lumaB = Luma(rgbB);
	finalColour = (lumaB < lumaMin || lumaB > lumaMax) ? rgbA : rgbB;

	// Grain: random, from the pixel and the frame, the same in all three channels, like the grain of black-and-white film
	uvec2 p = uvec2(gl_FragCoord.xy);
	float noise = float(Pcg(p.x + Pcg(p.y + Pcg(frame)))) / 4294967296.0;    // 0..1
	finalColour += (noise - 0.5) * grainStrength;

	// Faded to black when the player is caught, and back when they wake
	finalColour *= brightness;
}
