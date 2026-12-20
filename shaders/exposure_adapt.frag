#version 330 core

// The second step of the automatic exposure: the exposure that maps the picture's mean luminance to a set grey, within
// limits, and a step from the last frame's exposure towards it. Both in logs, as the eye judges brightness by ratios.

out float logExposure;

uniform sampler2D logLuminance;    // with mipmaps: the top one, 1 x 1, holds the mean of the log of the luminance
uniform int topLevel;
uniform sampler2D previous;        // the log of the last frame's exposure
uniform float blend;               // the share of the way to go: 1 adapts at once

// The grey the mean luminance is mapped to. Reinhard et al. (2002) call this the key and use 0.18 for an average scene;
// 0.115 gives the lit corridors the exposure of 1.2 they had before it adapted.
const float key = 0.115;
// The limits: half and twice the lit corridors' exposure. Below the lower one, a glance at a panel would black out the
// room; above the upper one, the eye would adapt to the dark sectors until they were no longer dark.
const float lowest = log(0.6), highest = log(2.4);

void main() {
	float meanLog = texelFetch(logLuminance, ivec2(0), topLevel).r;
	float target = clamp(log(key) - meanLog, lowest, highest);
	logExposure = mix(texelFetch(previous, ivec2(0), 0).r, target, blend);
}
