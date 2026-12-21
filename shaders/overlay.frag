#version 330 core

// Text over the picture, and the panels behind it: one colour for each, its alpha blended over the picture

uniform vec4 colour;

out vec4 fragColour;

void main() {
	fragColour = colour;
}
