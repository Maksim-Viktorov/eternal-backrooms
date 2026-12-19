#version 330 core

// The map view (key 6): floors in their zone's colour with the chunk borders light, wall tops dark,
// and the player as a red dot

in vec3 worldPosition;
in vec3 chunkPosition;
in vec3 worldNormal;
in vec2 uv;
flat in float material;

out vec3 finalColor;

uniform sampler2DArray materials;
uniform vec3 zoneTint;
uniform float chunkShade;            // dims chunks that are only kept until the player is far enough to free them
uniform vec3 playerPosition;

const float gamma = 2.2;

void main() {
	vec3 albedo = texture(materials, vec3(uv, material)).rgb;
	vec3 N = normalize(worldNormal);
	vec3 color = zoneTint * (0.55 + 0.45 * albedo.g);
	float toBorder = min(min(chunkPosition.x, 40.0 - chunkPosition.x), min(chunkPosition.z, 40.0 - chunkPosition.z));
	if (toBorder < 0.5) color = mix(color, vec3(1.0), 0.5);
	if (N.y > 0.5 && worldPosition.y > 1.0) color = vec3(0.06);
	if (distance(worldPosition.xz, playerPosition.xz) < 1.5) color = vec3(1.0, 0.1, 0.1);
	finalColor = pow(color * chunkShade, vec3(1.0 / gamma));
}
