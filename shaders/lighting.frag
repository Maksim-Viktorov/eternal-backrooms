#version 330 core

// The lighting pass: one full-screen triangle that lights every pixel from the G-buffer, in HDR.
// Each pixel is lit by the ceiling panels near it that no wall hides, all found in the light grid, and by the light
// that bounces around; then the haze is laid over it.

in vec2 screenUV;
out vec4 hdrColour;

uniform sampler2D gAlbedo;
uniform sampler2D gNormal;
uniform sampler2D gEmission;
uniform sampler2D gDepth;
uniform sampler2D lightGrid;           // each cell's panel, walls and bounced light (see render/light_grid.h)
uniform ivec2 gridCorner;              // the cell of the light grid's texel (0, 0)
uniform mat4 inverseViewProjection;    // from the screen back to positions measured from the floating origin
uniform vec3 cameraPosition;
uniform vec3 panelLight;               // the light a panel gives off at full brightness (colour times radiance)
uniform vec3 bounceLight;              // irradiance from light bouncing between surfaces, where all panels are on

const float PI = 3.14159265;
const int gridSize = 64;
const float cellSize = 2.5;
const vec3 panelInCell = vec3(1.25, 2.69, 0.9375);    // the middle of a cell's panel, 1 cm below the ceiling
const float panelArea = 1.25 * 0.625;                 // square metres
const float lightRange = 7.0;                         // metres: beyond this a panel adds nothing
const float F0 = 0.04;                                // how much a non-metal reflects when seen straight on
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

// The walls of a cell of the light grid (see render/light_grid.h); 0 outside the grid
int WallsOf(ivec2 cell) {
	ivec2 texel = cell - gridCorner;
	if (texel.x < 0 || texel.y < 0 || texel.x >= gridSize || texel.y >= gridSize) return 0;
	return int(texelFetch(lightGrid, texel, 0).b + 0.5);
}

// Whether the straight path from a to b, seen from above, crosses no wall. Walls stand on cell edges and run from
// the floor to the ceiling, so a path between two points in the maze is blocked exactly when its top-down shadow
// crosses one. The path is followed cell by cell, edge by edge (Amanatides and Woo 1987).
bool WallFree(vec2 a, vec2 b) {
	ivec2 cell = ivec2(floor(a / cellSize));
	ivec2 target = ivec2(floor(b / cellSize));
	vec2 d = b - a;
	ivec2 step = ivec2(d.x > 0.0 ? 1 : -1, d.y > 0.0 ? 1 : -1);
	// How far along the path (0 at a, 1 at b) the next x edge and the next z edge are, and the gap between edges
	vec2 nextEdge = (vec2(cell) + vec2(greaterThan(d, vec2(0.0)))) * cellSize;
	vec2 tNext = vec2(d.x != 0.0 ? (nextEdge.x - a.x) / d.x : 2.0, d.y != 0.0 ? (nextEdge.y - a.y) / d.y : 2.0);
	vec2 tGap = vec2(d.x != 0.0 ? cellSize / abs(d.x) : 2.0, d.y != 0.0 ? cellSize / abs(d.y) : 2.0);
	for (int i = 0; i < 8 && cell != target; ++i) {
		if (tNext.x < tNext.y) {
			// Across an edge of constant x: the west edge of the cell on its east side
			if ((WallsOf(step.x > 0 ? cell + ivec2(1, 0) : cell) & 1) != 0) return false;
			cell.x += step.x;
			tNext.x += tGap.x;
		} else {
			// Across an edge of constant z: the north edge of the cell on its south side
			if ((WallsOf(step.y > 0 ? cell + ivec2(0, 1) : cell) & 2) != 0) return false;
			cell.y += step.y;
			tNext.y += tGap.y;
		}
	}
	return true;
}

// Whether two cells side by side have no wall between them
bool OpenSide(ivec2 a, ivec2 b) {
	if (a.y == b.y) return (WallsOf(ivec2(max(a.x, b.x), a.y)) & 1) == 0;    // the west edge of the eastern one
	return (WallsOf(ivec2(a.x, max(a.y, b.y))) & 2) == 0;                    // the north edge of the southern one
}

// Whether two cells side by side, or corner to corner, have a way between them that no wall blocks
bool Open(ivec2 a, ivec2 b) {
	if (a.x == b.x || a.y == b.y) return OpenSide(a, b);
	ivec2 viaX = ivec2(b.x, a.y), viaZ = ivec2(a.x, b.y);
	return (OpenSide(a, viaX) && OpenSide(viaX, b)) || (OpenSide(a, viaZ) && OpenSide(viaZ, b));
}

// How much of the bounced light reaches a point: the light grid's averages for the four cells nearest to it,
// blended smoothly so that no steps show at cell edges, but leaving out any cell that a wall cuts off from
// the point's own cell, so that no light seeps through walls
float BounceShare(vec3 position) {
	ivec2 own = ivec2(floor(position.xz / cellSize));
	vec2 s = position.xz / cellSize - 0.5;    // in cells, measured from the middle of cell (0, 0)
	ivec2 base = ivec2(floor(s));
	vec2 f = s - vec2(base);
	float sum = 0.0, weight = 0.0;
	for (int j = 0; j < 2; ++j) {
		for (int i = 0; i < 2; ++i) {
			ivec2 c = base + ivec2(i, j);
			ivec2 texel = c - gridCorner;
			if (texel.x < 0 || texel.y < 0 || texel.x >= gridSize || texel.y >= gridSize) continue;
			if (c != own && !Open(own, c)) continue;
			float w = (i == 1 ? f.x : 1.0 - f.x) * (j == 1 ? f.y : 1.0 - f.y);
			sum += w * texelFetch(lightGrid, texel, 0).a;
			weight += w;
		}
	}
	return weight > 0.0 ? sum / weight : 0.0;
}

// The GGX (Trowbridge-Reitz) distribution of microfacet normals (Walter et al. 2007), for alpha = roughness squared
float DistributionGGX(float NdotH, float alpha) {
	float a2 = alpha * alpha;
	float d = NdotH * NdotH * (a2 - 1.0) + 1.0;
	return a2 / (PI * d * d);
}

// Smith's height-correlated masking and shadowing for GGX, with the 1 / (4 NdotL NdotV) of the microfacet model
// folded in (Heitz 2014)
float VisibilitySmithGGX(float NdotV, float NdotL, float alpha) {
	float a2 = alpha * alpha;
	float v = NdotL * sqrt(NdotV * NdotV * (1.0 - a2) + a2);
	float l = NdotV * sqrt(NdotL * NdotL * (1.0 - a2) + a2);
	return 0.5 / (v + l);
}

// The light a surface at `position`, facing N, sends towards the eye (along V) from the panels around it that no
// wall hides: Lambert's diffuse term plus a GGX microfacet specular term (Cook and Torrance 1982)
vec3 PanelLighting(vec3 position, vec3 N, vec3 V, vec3 albedo, float roughness) {
	ivec2 cell = ivec2(floor(position.xz / cellSize));
	float NdotV = max(dot(N, V), 1e-4);
	float alpha = roughness * roughness;
	vec3 radiance = vec3(0.0);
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
			vec3 E = panelLight * intensity * NdotL * window * window / (distance2 + 0.25);
			if (max(E.r, max(E.g, E.b)) < 0.002) continue;    // too faint to see: not worth following the path
			if (!WallFree(position.xz, position.xz + toLight.xz)) continue;

			// Fresnel (Schlick 1994): surfaces reflect more at grazing angles; what is not reflected is diffused
			vec3 H = normalize(L + V);
			float F = F0 + (1.0 - F0) * pow(1.0 - max(dot(V, H), 0.0), 5.0);
			// A panel is not a point: widening the highlight by the panel's apparent size keeps it from shrinking
			// to a dot on glossy surfaces (after Karis 2013)
			float alphaWide = min(1.0, alpha + 0.3 * inversesqrt(distance2));
			float specular = DistributionGGX(max(dot(N, H), 0.0), alphaWide) * VisibilitySmithGGX(NdotV, NdotL, alpha);
			radiance += E * ((1.0 - F) * albedo / PI + F * specular);
		}
	}
	return radiance;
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
	vec4 normalRoughness = texture(gNormal, screenUV);
	vec3 N = OctahedralDecode(normalRoughness.xy);
	vec3 V = normalize(cameraPosition - position);
	vec3 emission = texture(gEmission, screenUV).rgb;

	vec3 bounce = bounceLight * BounceShare(position);

	// The bounced light comes from all around, so only its diffuse part counts: albedo / pi of it (Lambert)
	vec3 colour = PanelLighting(position, N, V, albedo, normalRoughness.z) + albedo / PI * bounce + emission;

	// Haze that thickens with distance squared: clear nearby, 18% at 20 m, 55% at 40 m, 96% at 80 m,
	// so the edge of the built maze (at least 80 m away) is never seen
	float d = distance(position, cameraPosition) / hazeDistance;
	colour = mix(haze, colour, exp(-d * d));

	hdrColour = vec4(colour, 1.0);
}
