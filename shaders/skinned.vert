#version 330 core

// Skinned meshes (src/anim/): the monster, and the plants grown on skeletons of their own. Each vertex follows up to
// four joints, by its weights: linear blend skinning, as in Lab 4. With gbuffer.frag for the G-buffer, and with
// shadow.frag for the flashlight's shadow map.

layout(location = 0) in vec3 vertexPosition;    // in the bind pose
layout(location = 1) in vec3 vertexNormal;
layout(location = 2) in vec2 vertexUV;
layout(location = 3) in uvec4 vertexJoints;
layout(location = 4) in vec4 vertexWeights;

out vec3 worldPosition;    // measured from the floating origin
out vec3 worldNormal;
out vec2 uv;
flat out float material;

uniform mat4 viewProjection;
uniform mat4 model;            // where the mesh stands, measured from the floating origin
uniform mat4 joints[64];       // the skinning matrices: each joint's transform times its inverse bind matrix
uniform float meshMaterial;    // in the Material list of src/world/chunk_mesh.h

void main() {
	mat4 skin = vertexWeights.x * joints[vertexJoints.x] + vertexWeights.y * joints[vertexJoints.y]
		+ vertexWeights.z * joints[vertexJoints.z] + vertexWeights.w * joints[vertexJoints.w];
	vec4 position = model * skin * vec4(vertexPosition, 1.0);
	worldPosition = position.xyz;
	worldNormal = mat3(model) * mat3(skin) * vertexNormal;
	uv = vertexUV;
	material = meshMaterial;
	gl_Position = viewProjection * position;
}
