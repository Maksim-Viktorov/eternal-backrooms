#version 330 core

// The skeleton view: the creatures' bones as lines from each joint to its parent's, and their joints as dots, drawn
// over the final picture (src/render/renderer.cpp)

layout(location = 0) in vec3 position;    // measured from the floating origin

uniform mat4 viewProjection;

void main() {
	gl_Position = viewProjection * vec4(position, 1.0);
	gl_PointSize = 5.0;
}
