#version 330 core

// Input: only the position is needed to compute depth
layout(location = 0) in vec3 vertexPosition;

// Light-space view-projection matrix
uniform mat4 lightSpaceMatrix;

void main() {
	gl_Position = lightSpaceMatrix * vec4(vertexPosition, 1);
}
