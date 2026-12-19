#version 330 core

// The maze's surfaces. Until the lighting arrives, a surface is lit by a soft placeholder light that depends only
// on which way it faces, so that floors, walls and ceilings can be told apart; the ceiling panels glow; and a warm
// haze hides the distance, which is also where the maze stops being built.

in vec3 worldPosition;
in vec3 chunkPosition;
in vec3 worldNormal;
in vec2 uv;
flat in float material;
flat in vec2 panelLight;    // ceiling panels: how bright (0 for a dead one), and the flicker pattern (negative: steady)

out vec3 finalColor;

uniform sampler2DArray materials;    // one layer per material, sRGB, so the colours arrive linear
uniform vec3 cameraPosition;
uniform float time;                  // seconds

// The map view (key 6): the maze from above, each chunk coloured by its zone
uniform int mapView;
uniform vec3 zoneTint;
uniform float chunkShade;            // dims chunks that are only kept until the player is far enough to free them
uniform vec3 playerPosition;

const float gamma = 2.2;
const vec3 haze = vec3(0.23, 0.19, 0.085);           // the colour of the distance, warm and yellow
const float hazeDistance = 45.0;                      // metres; see below
const vec3 panelColour = vec3(1.0, 0.95, 0.80);       // a warm white fluorescent tube

// PCG hash (Jarzynski and Olano 2020): 32 random bits from 32 bits
uint Hash(uint v) {
	uint state = v * 747796405u + 2891336453u;
	uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

float Random(uint v) {
	return float(Hash(v)) / 4294967295.0;
}

// A failing tube: in some two-second spells it stutters, blinking on and off 14 times a second.
// The pattern (0..1) makes every panel fail differently.
float Flicker(float pattern, float t) {
	uint panel = uint(pattern * 256.0);
	uint spell = uint(t / 2.0);
	if (Random(panel * 7919u + spell * 104729u) > 0.35) return 1.0;
	uint blink = uint(t * 14.0);
	return Random(panel * 15485863u + blink * 32452843u) < 0.5 ? 0.08 : 1.0;
}

void main() {
	vec3 albedo = texture(materials, vec3(uv, material)).rgb;
	vec3 N = normalize(worldNormal);

	if (mapView == 1) {
		// Floors in the zone's colour with the chunk borders light, wall tops dark, and the player as a red dot
		vec3 color = zoneTint * (0.55 + 0.45 * albedo.g);
		float toBorder = min(min(chunkPosition.x, 40.0 - chunkPosition.x), min(chunkPosition.z, 40.0 - chunkPosition.z));
		if (toBorder < 0.5) color = mix(color, vec3(1.0), 0.5);
		if (N.y > 0.5 && worldPosition.y > 1.0) color = vec3(0.06);
		if (distance(worldPosition.xz, playerPosition.xz) < 1.5) color = vec3(1.0, 0.1, 0.1);
		finalColor = pow(color * chunkShade, vec3(1.0 / gamma));
		return;
	}

	// Placeholder light: brightest on floors, darker on ceilings, a little different on each side of a wall
	float facing = 0.62 + 0.18 * N.y + 0.06 * N.x + 0.03 * N.z;
	vec3 color = albedo * 0.55 * facing;

	// The panels glow, unless dead; a failing one stutters
	if (panelLight.x > 0.0) {
		float on = panelLight.y < 0.0 ? 1.0 : Flicker(panelLight.y, time);
		color = mix(color, panelColour * 1.3, on);
	}

	// Haze that thickens with distance squared: clear nearby, 18% at 20 m, 55% at 40 m, 96% at 80 m,
	// so the edge of the built maze (at least 80 m away) is never seen
	float d = distance(worldPosition, cameraPosition) / hazeDistance;
	color = mix(haze, color, exp(-d * d));

	finalColor = pow(color, vec3(1.0 / gamma));
}
