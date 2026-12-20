#version 330 core

// Tone mapping: from the lit picture in HDR to the screen. First the bloom's glow is mixed in; then, after the exposure
// (from the automatic exposure, render/auto_exposure.h), a fit of the ACES film curve (Narkowicz 2016) squeezes any
// brightness into 0..1: it has a darker toe than Reinhard's c / (1 + c), for more contrast, and still lets bright
// panels roll off to white instead of clipping; then gamma 2.2, as the screen expects.

in vec2 screenUV;
out vec3 finalColour;

uniform sampler2D hdr;
uniform sampler2D bloom;        // the glow, at half size: the sum of its six levels
uniform sampler2D logExposure;    // 1 x 1: the log of the exposure
uniform float bloomStrength;    // how much of the glow is mixed in; 0 when bloom is off

vec3 AcesFilm(vec3 x) {
	return clamp(x * (2.51 * x + 0.03) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);
}

void main() {
	vec3 c = texelFetch(hdr, ivec2(gl_FragCoord.xy), 0).rgb;
	if (bloomStrength > 0.0) c = mix(c, texture(bloom, screenUV).rgb / 6.0, bloomStrength);    // the mean of the six levels
	float exposure = exp(texelFetch(logExposure, ivec2(0), 0).r);
	finalColour = pow(AcesFilm(c * exposure), vec3(1.0 / 2.2));
}
