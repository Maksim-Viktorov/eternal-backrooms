#version 330 core

// One triangle that covers the whole screen, for the full-screen passes. It needs no vertex buffer: its corners,
// (-1, -1), (3, -1) and (-1, 3), come from gl_VertexID, and the GPU clips away the part off the screen.

out vec2 screenUV;    // 0..1 across the screen

void main() {
	vec2 corner = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
	screenUV = corner;
	gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
