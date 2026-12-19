#version 330 core

// Shadow maps: the maze seen from a light, keeping only the depth of the nearest surface in each direction

layout(location = 0) in vec3 vertexPosition;

uniform mat4 lightViewProjection;
uniform vec3 chunkOffset;

void main() {
	gl_Position = lightViewProjection * vec4(vertexPosition + chunkOffset, 1.0);
}
