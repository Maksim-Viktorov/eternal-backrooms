#version 330 core

uniform vec3 colour;

out vec4 colourOut;

void main() {
	colourOut = vec4(colour, 1.0);
}
