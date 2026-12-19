#version 330 core

// The lighting pass: one full-screen triangle that lights every pixel from the G-buffer, in HDR.
// Each pixel is lit by the ceiling panels near it, found in the light grid, then the haze is laid over it.

in vec2 screenUV;
out vec4 hdrColour;

uniform sampler2D gAlbedo;
uniform sampler2D gNormal;
uniform sampler2D gEmission;
uniform sampler2D gDepth;
uniform sampler2D lightGrid;           // each cell's panel: how brightly it shines now (see render/light_grid.h)
uniform ivec2 gridCorner;              // the cell of the light grid's texel (0, 0)
uniform mat4 inverseViewProjection;    // from the screen back to positions measured from the floating origin
uniform vec3 cameraPosition;
uniform vec3 panelLight;               // the light a panel gives off at full brightness (colour times radiance)
uniform vec3 ambient;                  // light from everywhere, standing in for the light that bounces off surfaces

const float PI = 3.14159265;
const int gridSize = 64;
const float cellSize = 2.5;
const vec3 panelInCell = vec3(1.25, 2.69, 0.9375);    // the middle of a cell's panel, 1 cm below the ceiling
const float panelArea = 1.25 * 0.625;                 // square metres
const float lightRange = 7.0;                         // metres: beyond this a panel adds nothing
const vec3 haze = vec3(0.23, 0.19, 0.085);            // the colour of the distance, warm and yellow
const float hazeDistance = 45.0;                      // metres; see below

vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec3 OctahedralDecode(vec2 e) {
	vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
	if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * SignNotZero(n.xy);
	return normalize(n);
}

// The light that reaches a point at `position`, facing N, from the panels around it, as irradiance
vec3 PanelIrradiance(vec3 position, vec3 N) {
	ivec2 cell = ivec2(floor(position.xz / cellSize));
	vec3 irradiance = vec3(0.0);
	// A panel more than 3 cells away along x or z is more than 7.5 m away, beyond lightRange
	for (int dz = -3; dz <= 3; ++dz) {
		for (int dx = -3; dx <= 3; ++dx) {
			ivec2 c = cell + ivec2(dx, dz);
			ivec2 texel = c - gridCorner;
			if (texel.x < 0 || texel.y < 0 || texel.x >= gridSize || texel.y >= gridSize) continue;
			float brightness = texelFetch(lightGrid, texel, 0).r;
			if (brightness <= 0.0) continue;

			vec3 toLight = vec3(c.x * cellSize, 0.0, c.y * cellSize) + panelInCell - position;
			float distance2 = dot(toLight, toLight);
			vec3 L = toLight * inversesqrt(distance2);
			float NdotL = dot(N, L);
			if (NdotL <= 0.0 || L.y <= 0.0) continue;

			// A panel is a flat Lambertian emitter facing down: seen at an angle from straight below, its light falls
			// with the cosine of that angle (L.y). Its light then falls with the distance squared, softened by
			// adding a quarter square metre, as a panel is not a point; and Karis's window brings it smoothly to 0
			// at lightRange, so that only nearby panels need to be visited (Karis 2013).
			float intensity = brightness * panelArea * L.y;
			float window = clamp(1.0 - pow(distance2 / (lightRange * lightRange), 2.0), 0.0, 1.0);
			irradiance += panelLight * intensity * NdotL * window * window / (distance2 + 0.25);
		}
	}
	return irradiance;
}

void main() {
	float depth = texture(gDepth, screenUV).r;
	if (depth == 1.0) {
		hdrColour = vec4(haze, 1.0);    // nothing was drawn here
		return;
	}
	// The pixel's position, from its place on the screen and its depth
	vec4 p = inverseViewProjection * vec4(screenUV * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
	vec3 position = p.xyz / p.w;

	vec3 albedo = texture(gAlbedo, screenUV).rgb;
	vec3 N = OctahedralDecode(texture(gNormal, screenUV).xy);
	vec3 emission = texture(gEmission, screenUV).rgb;

	// Lambert's law: a matt surface sends the light it receives out equally in all directions, albedo / pi of it
	vec3 colour = albedo / PI * (PanelIrradiance(position, N) + ambient) + emission;

	// Haze that thickens with distance squared: clear nearby, 18% at 20 m, 55% at 40 m, 96% at 80 m,
	// so the edge of the built maze (at least 80 m away) is never seen
	float d = distance(position, cameraPosition) / hazeDistance;
	colour = mix(haze, colour, exp(-d * d));

	hdrColour = vec4(colour, 1.0);
}
