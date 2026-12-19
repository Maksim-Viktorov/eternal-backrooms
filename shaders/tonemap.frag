#version 330 core

// Tone mapping: from the lit picture in HDR to the screen. Reinhard's curve, c / (1 + c), squeezes any brightness
// into 0..1, so bright panels no longer clip; then gamma 2.2, as the screen expects.

in vec2 screenUV;
out vec3 finalColour;

uniform sampler2D hdr;
uniform float exposure;

void main() {
	vec3 c = texture(hdr, screenUV).rgb * exposure;
	c = c / (1.0 + c);
	finalColour = pow(c, vec3(1.0 / 2.2));
}
