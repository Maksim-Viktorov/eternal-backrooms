#version 330 core

// The maze's chunks. A chunk's vertices are measured from its own corner, and chunkOffset is where that corner is,
// measured from the floating origin, so every number here stays small however far the player has gone.

layout(location = 0) in vec3 vertexPosition;
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in vec2 vertexUV;
layout(location = 3) in float vertexMaterial;
layout(location = 4) in vec2 vertexLight;

out vec3 worldPosition;    // measured from the floating origin
out vec3 chunkPosition;    // measured from the chunk's corner
out vec3 worldNormal;
out vec2 uv;
flat out float material;
flat out vec2 panelLight;

uniform mat4 viewProjection;
uniform vec3 chunkOffset;
uniform int mapView;

void main() {
	vec3 position = vertexPosition;
	if (mapView == 1 && vertexNormal.y > 0.5 && position.y > 1.0) {
		// In the map view, seen from far above, a 12 cm wall is thinner than a pixel and would vanish, so the tops of
		// walls and posts are widened to 0.5 m. They all lie along cell edges (every 2.5 m), so each corner of a top
		// that is within 7 cm of a cell edge moves out to 25 cm from it. Pillar tops are further out and stay as they are.
		for (int axis = 0; axis < 3; axis += 2) {
			float edge = round(position[axis] / 2.5) * 2.5;
			float away = position[axis] - edge;
			if (abs(away) < 0.07) position[axis] = edge + sign(away) * 0.25;
		}
	}
	worldPosition = position + chunkOffset;
	chunkPosition = position;
	worldNormal = vertexNormal;
	uv = vertexUV;
	material = vertexMaterial;
	panelLight = vertexLight;
	gl_Position = viewProjection * vec4(worldPosition, 1.0);
}
