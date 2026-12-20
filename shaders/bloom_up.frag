#version 330 core

// One growing step of the bloom (Jimenez 2014): the smaller picture spread with a 3 x 3 tent filter, and added, by
// blending, to the bigger one, which already holds its own shrunk copy of the lit picture

in vec2 screenUV;
out vec3 colour;

uniform sampler2D source;
uniform vec2 sourceTexel;    // the size of one of the source's texels, in UV

void main() {
	vec2 t = sourceTexel;
	vec3 sum = texture(source, screenUV).rgb * 4.0;
	sum += (texture(source, screenUV + vec2(t.x, 0.0)).rgb + texture(source, screenUV - vec2(t.x, 0.0)).rgb
		+ texture(source, screenUV + vec2(0.0, t.y)).rgb + texture(source, screenUV - vec2(0.0, t.y)).rgb) * 2.0;
	sum += texture(source, screenUV + t).rgb + texture(source, screenUV - t).rgb
		+ texture(source, screenUV + vec2(t.x, -t.y)).rgb + texture(source, screenUV + vec2(-t.x, t.y)).rgb;
	colour = sum / 16.0;
}
