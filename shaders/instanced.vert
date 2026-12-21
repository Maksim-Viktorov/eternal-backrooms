#version 330 core

// The moths, all drawn at once (instancing): one small mesh, and for each moth where it is, which way it flies and how
// far its wings are raised (src/creatures/moths.h). Into the G-buffer, through gbuffer.frag, as the creatures are.

layout(location = 0) in vec3 vertexPosition;    // the moth flying along +z, its back up (+y), its wings along x
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in vec2 vertexUV;
layout(location = 3) in float vertexWing;       // -1 or 1 on a wing, by its side; 0 on the body
layout(location = 4) in vec4 instancePlace;     // where it is, measured from the floating origin; w: its wings' angle up
layout(location = 5) in vec4 instanceHeading;   // xyz: which way it flies, of unit length

uniform mat4 viewProjection;
uniform float meshMaterial;    // in the Material list of src/world/chunk_mesh.h

out vec3 worldPosition;    // measured from the floating origin
out vec3 worldNormal;
out vec2 uv;
flat out float material;

void main() {
	// Raise each wing about the body's long axis (z): the one on +x turned by the angle, the one on -x by minus it
	float angle = instancePlace.w * vertexWing;
	float c = cos(angle), s = sin(angle);
	mat3 flap = mat3(c, s, 0.0, -s, c, 0.0, 0.0, 0.0, 1.0);    // columns
	// The moth's frame: z along its heading, y as near up as that allows, x across
	vec3 forward = instanceHeading.xyz;
	vec3 side = normalize(cross(vec3(0.0, 1.0, 0.0), forward));
	mat3 frame = mat3(side, cross(forward, side), forward);
	worldPosition = instancePlace.xyz + frame * (flap * vertexPosition);
	worldNormal = frame * (flap * vertexNormal);
	uv = vertexUV;
	material = meshMaterial;
	gl_Position = viewProjection * vec4(worldPosition, 1.0);
}
