#version 330 core

// The first step of the automatic exposure: the log of the lit picture's luminance, into a small copy whose mipmaps
// then give its mean. Each texel of the copy takes four bilinear taps, 4 x 4 pixels, so that a small bright spot is
// not missed for falling between texels.

in vec2 screenUV;
out float logLuminance;

uniform sampler2D hdr;
uniform vec2 hdrTexel;    // the size of one of the lit picture's pixels, in UV

void main() {
	vec3 c = texture(hdr, screenUV + hdrTexel * vec2(-1.0, -1.0)).rgb + texture(hdr, screenUV + hdrTexel * vec2(1.0, -1.0)).rgb
		+ texture(hdr, screenUV + hdrTexel * vec2(-1.0, 1.0)).rgb + texture(hdr, screenUV + hdrTexel * vec2(1.0, 1.0)).rgb;
	float luminance = dot(c * 0.25, vec3(0.2126, 0.7152, 0.0722));
	logLuminance = log(luminance + 1e-4);    // plus a little, as black has no log
}
