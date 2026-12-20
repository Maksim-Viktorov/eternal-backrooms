#version 330 core

// Tone mapping: from the lit picture in HDR to the screen. First the bloom's glow is mixed in; then Reinhard's curve,
// c / (1 + c), squeezes any brightness into 0..1, so bright panels no longer clip; then gamma 2.2, as the screen expects.

in vec2 screenUV;
out vec3 finalColour;

uniform sampler2D hdr;
uniform sampler2D bloom;        // the glow, at half size: the sum of its six levels
uniform float exposure;
uniform float bloomStrength;    // how much of the glow is mixed in; 0 when bloom is off

void main() {
	vec3 c = texelFetch(hdr, ivec2(gl_FragCoord.xy), 0).rgb;
	if (bloomStrength > 0.0) c = mix(c, texture(bloom, screenUV).rgb / 6.0, bloomStrength);    // the mean of the six levels
	c *= exposure;
	c = c / (1.0 + c);
	finalColour = pow(c, vec3(1.0 / 2.2));
}
