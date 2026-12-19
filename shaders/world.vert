#version 330 core

// The maze's chunks. A chunk's vertices are measured from its own corner, and chunkOffset is where that corner is,
// measured from the floating origin, so every number here stays small however far the player has gone.

layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in vec2 vertexUV;
layout(location = 3) in float vertexMaterial;
layout(location = 4) in vec2 vertexLight;

out vec3 worldPosition;    // measured from the floating origin
out vec3 worldNormal;
out vec2 uv;
flat out float material;
flat out vec2 panelLight;

uniform mat4 viewProjection;
uniform vec3 chunkOffset;

void main() {
	worldPosition = vertexPosition + chunkOffset;
	worldNormal = vertexNormal;
	uv = vertexUV;
	material = vertexMaterial;
	panelLight = vertexLight;
	gl_Position = viewProjection * vec4(worldPosition, 1.0);
}
