#version 330 core

// The lighting pass: one full-screen triangle that lights every pixel from the G-buffer, in HDR.
// Each pixel is lit by the ceiling panels near it that no wall hides, all found in the light grid, and by the light
// that bounces around, from the light probes; then the haze is laid over it.

in vec2 screenUV;
out vec4 hdrColour;

uniform sampler2D gAlbedo;
uniform sampler2D gNormal;
uniform sampler2D gEmission;
uniform sampler2D gDepth;
uniform sampler2D lightGrid;           // each cell's panel, walls and bounced light (see render/light_grid.h)
uniform sampler2D occlusion;           // ambient occlusion at half resolution (see render/ambient_occlusion.h)
uniform bool occlusionOn;
uniform sampler2DArrayShadow panelShadows;    // the nearest panels' shadow maps, five faces each (see render/shadows.h)
uniform ivec2 gridCorner;              // the cell of the light grid's texel (0, 0)
uniform mat4 inverseViewProjection;    // from the screen back to positions measured from the floating origin
uniform vec3 cameraPosition;
uniform vec3 panelLight;               // the light a panel gives off at full brightness (colour times radiance)
uniform vec3 bounceLight;              // irradiance from light bouncing between surfaces, where all panels are on

// The light probes, ray traced on the CPU (see rt/probes.h): one irradiance map of 8 x 8 texels, with its border, for
// each probe of a grid of 32 x 32 cells that wraps around the atlas
uniform sampler2D probeAtlas;
uniform bool giOn;                     // whether the bounced light comes from the probes, or from the light grid
uniform bool giOnly;                   // the debug view of the bounced light alone
uniform ivec2 probeCorner;             // the cell in the probes' grid's corner
uniform ivec2 probeSlotOffset;         // where cell (0, 0) sits in the wrapped grid

// The flashlight: a spotlight with a soft edge, and its shadow map
uniform vec3 flashlightLight;          // its intensity (irradiance at 1 m, straight ahead); 0 when it is off
uniform vec3 flashlightPosition;
uniform vec3 flashlightDirection;
uniform mat4 flashlightViewProjection;
uniform sampler2DShadow flashlightShadow;

const float PI = 3.14159265;
const int gridSize = 64;
const float cellSize = 2.5;
const vec3 panelInCell = vec3(1.25, 2.69, 0.9375);    // the middle of a cell's panel, 1 cm below the ceiling
const float panelArea = 1.25 * 0.625;                 // square metres
const float lightRange = 7.0;                         // metres: beyond this a panel adds nothing
const float F0 = 0.04;                                // how much a non-metal reflects when seen straight on
const float flashlightInner = 0.94;                   // cosines of the flashlight beam's angles: full brightness
const float flashlightOuter = 0.90;                   // within 20 degrees, fading to nothing at 26 degrees
const float flashlightRange = 30.0;                   // metres
const float panelShadowNear = 0.05;                   // metres: the near and far planes of the panels' shadow maps,
const float panelShadowFar = 7.5;                     // as in render/shadows.cpp
const vec3 haze = vec3(0.23, 0.19, 0.085);            // the colour of the distance, warm and yellow
const int probeGridSize = 32;                         // the light probes' grid, and their atlas in texels,
const vec2 probeAtlasSize = vec2(256.0, 512.0);       // as in rt/probes.h
const float hazeDistance = 45.0;                      // metres; see below

vec2 SignNotZero(vec2 v) {
	return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}
vec3 OctahedralDecode(vec2 e) {
	vec3 n = vec3(e, 1.0 - abs(e.x) - abs(e.y));
	if (n.z < 0.0) n.xy = (1.0 - abs(n.yx)) * SignNotZero(n.xy);
	return normalize(n);
}
vec2 OctahedralEncode(vec3 n) {
	vec2 e = n.xy / (abs(n.x) + abs(n.y) + abs(n.z));
	if (n.z < 0.0) e = (1.0 - abs(e.yx)) * SignNotZero(e);
	return e;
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

// The irradiance of the bounced light at a point facing N, from the light probes (DDGI, Majercik et al. 2019), with
// the wall map in place of DDGI's visibility tests: from the probes of the four cells nearest to the point that no wall
// cuts off from its own cell, at both heights, weighted by how near they are and by how much they face the surface,
// leaving out those not traced yet (whose maps hold 0 in alpha). The point is taken 10 cm off the surface, so that a
// wall's face counts as in the cell it faces. rt/shade.cpp reads them the same way. False where no probe is left.
bool ProbeIrradiance(vec3 position, vec3 N, out vec3 irradiance) {
	vec3 p = position + N * 0.1;
	ivec2 own = ivec2(floor(p.xz / cellSize));
	vec2 s = p.xz / cellSize - 0.5;    // in cells, measured from the middle of cell (0, 0)
	ivec2 base = ivec2(floor(s));
	vec2 f = s - vec2(base);
	float up = clamp((p.y - 0.6) / 1.4, 0.0, 1.0);                   // from the probes at 0.6 m to those at 2.0 m
	vec2 inMap = 1.0 + (OctahedralEncode(N) * 0.5 + 0.5) * 6.0;    // where N falls in a map, in texels past its corner
	vec3 sum = vec3(0.0);
	float weights = 0.0;
	for (int j = 0; j < 2; ++j) {
		for (int i = 0; i < 2; ++i) {
			ivec2 c = base + ivec2(i, j);
			ivec2 inGrid = c - probeCorner;
			if (inGrid.x < 0 || inGrid.y < 0 || inGrid.x >= probeGridSize || inGrid.y >= probeGridSize) continue;
			if (c != own && !Open(own, c)) continue;
			float closeness = (i == 1 ? f.x : 1.0 - f.x) * (j == 1 ? f.y : 1.0 - f.y);
			ivec2 slot = (c + probeSlotOffset) & (probeGridSize - 1);
			for (int level = 0; level < 2; ++level) {
				vec3 probe = vec3((float(c.x) + 0.5) * cellSize, level == 0 ? 0.6 : 2.0, (float(c.y) + 0.5) * cellSize);
				float facing = 0.5 * (dot(normalize(probe - position), N) + 1.0);
				// Bilinearly between the map's texels, which the border carries smoothly over its edges
				vec2 texel = vec2(slot.x, level * probeGridSize + slot.y) * 8.0 + inMap;
				vec4 e = textureLod(probeAtlas, texel / probeAtlasSize, 0.0);
				float w = closeness * (level == 1 ? up : 1.0 - up) * (facing * facing + 0.2) * e.a;
				sum += w * e.rgb;
				weights += w;
			}
		}
	}
	irradiance = weights > 0.0 ? sum / weights : vec3(0.0);
	return weights > 0.0;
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

// How much of the light arriving from L a surface sends towards the eye (along V): Lambert's diffuse term plus a
// GGX microfacet specular term (Cook and Torrance 1982). alphaWide is alpha widened for the light's size.
vec3 Reflectance(vec3 N, vec3 V, vec3 L, float NdotL, vec3 albedo, float alpha, float alphaWide) {
	// Fresnel (Schlick 1994): surfaces reflect more at grazing angles; what is not reflected is diffused
	vec3 H = normalize(L + V);
	float F = F0 + (1.0 - F0) * pow(1.0 - max(dot(V, H), 0.0), 5.0);
	float NdotV = max(dot(N, V), 1e-4);
	float specular = DistributionGGX(max(dot(N, H), 0.0), alphaWide) * VisibilitySmithGGX(NdotV, NdotL, alpha);
	return (1.0 - F) * albedo / PI + F * specular;
}

// How much of the bounced light reaches this pixel, from the half-size ambient occlusion: the four texels around it,
// weighted by how near they are (bilinear) and by how close their distance from the camera is to this pixel's, so that
// occlusion does not spread across edges (a joint bilateral upsample, Kopf et al. 2007)
float Occlusion(float toCamera) {
	if (!occlusionOn) return 1.0;
	// Texel (i, j) stands for the G-buffer pixel (2i, 2j), so this pixel lies at (x - 0.5) / 2 among the texels
	vec2 p = (gl_FragCoord.xy - 0.5) * 0.5;
	ivec2 base = ivec2(floor(p));
	vec2 f = p - vec2(base);
	ivec2 last = textureSize(occlusion, 0) - 1;
	float sum = 0.0, weights = 0.0;
	for (int i = 0; i < 4; ++i) {
		ivec2 offset = ivec2(i & 1, i >> 1);
		vec2 s = texelFetch(occlusion, clamp(base + offset, ivec2(0), last), 0).rg;
		vec2 bilinear = mix(1.0 - f, f, vec2(offset));
		float w = bilinear.x * bilinear.y * max(1.0e-3, 1.0 - abs(s.g - toCamera) / (0.05 * toCamera + 0.1));
		sum += s.r * w;
		weights += w;
	}
	return sum / weights;
}

// Interleaved gradient noise (Jimenez 2014): a different number in 0..1 for each pixel, without visible pattern
float PixelNoise() {
	return fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
}

// Points spread evenly over the unit disc (a Poisson disc), for soft shadow edges
const vec2 poissonDisc[8] = vec2[8](
	vec2(-0.326, -0.406), vec2(-0.840, -0.074), vec2(-0.696, 0.457), vec2(-0.203, 0.621),
	vec2(0.962, -0.195), vec2(0.473, -0.480), vec2(0.519, 0.767), vec2(0.185, -0.893));

// The faces of a panel's shadow map, as in render/shadows.cpp: where each looks, and its right and up directions
// (what glm::lookAt makes of them)
const vec3 faceForward[5] = vec3[5](vec3(0, -1, 0), vec3(1, 0, 0), vec3(-1, 0, 0), vec3(0, 0, 1), vec3(0, 0, -1));
const vec3 faceRight[5] = vec3[5](vec3(1, 0, 0), vec3(0, 0, 1), vec3(0, 0, -1), vec3(-1, 0, 0), vec3(1, 0, 0));
const vec3 faceUp[5] = vec3[5](vec3(0, 0, -1), vec3(0, 1, 0), vec3(0, 1, 0), vec3(0, 1, 0), vec3(0, 1, 0));

// How much of a panel's light reaches a point (0 to 1), from the panel's shadow map in `slot`. The face that sees the
// point is the one along the biggest component of the direction from the light; there the point lands at
// (right, up) / forward, as with any 90-degree perspective camera, and its depth follows the same projection.
float PanelVisibility(int slot, vec3 light, vec3 position, vec3 N) {
	vec3 d = position + N * 0.02 - light;    // from two centimetres off the surface
	vec3 a = abs(d);
	int face = (d.y < 0.0 && a.y >= a.x && a.y >= a.z) ? 0 : (a.x >= a.z ? (d.x > 0.0 ? 1 : 2) : (d.z > 0.0 ? 3 : 4));
	float z = dot(d, faceForward[face]);
	if (z <= panelShadowNear) return 1.0;
	vec2 uv = vec2(dot(d, faceRight[face]), dot(d, faceUp[face])) / z * 0.5 + 0.5;
	const float n = panelShadowNear, f = panelShadowFar;
	float depth = ((f + n) / (f - n) - 2.0 * f * n / ((f - n) * z)) * 0.5 + 0.5;
	float layer = float(slot * 5 + face);
	// Percentage-closer filtering on four points of a disc that turns from pixel to pixel
	float angle = 6.2831853 * PixelNoise();
	mat2 turn = mat2(cos(angle), sin(angle), -sin(angle), cos(angle));
	float visible = 0.0;
	for (int i = 0; i < 4; ++i) {
		visible += texture(panelShadows, vec4(uv + turn * poissonDisc[i * 2] * (2.5 / 256.0), layer, depth));
	}
	return visible / 4.0;
}

// The light a surface at `position`, facing N, sends towards the eye (along V) from the panels around it that nothing
// hides: by its shadow map where the panel has one, else by the wall map
vec3 PanelLighting(vec3 position, vec3 N, vec3 V, vec3 albedo, float roughness) {
	ivec2 cell = ivec2(floor(position.xz / cellSize));
	float alpha = roughness * roughness;
	vec3 radiance = vec3(0.0);
	// A panel more than 3 cells away along x or z is more than 7.5 m away, beyond lightRange
	for (int dz = -3; dz <= 3; ++dz) {
		for (int dx = -3; dx <= 3; ++dx) {
			ivec2 c = cell + ivec2(dx, dz);
			ivec2 texel = c - gridCorner;
			if (texel.x < 0 || texel.y < 0 || texel.x >= gridSize || texel.y >= gridSize) continue;
			vec4 cellData = texelFetch(lightGrid, texel, 0);
			float brightness = cellData.r;
			if (brightness <= 0.0) continue;
			int slot = int(cellData.g + 0.5) - 1;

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
			if (max(E.r, max(E.g, E.b)) < 0.002) continue;    // too faint to see: not worth a shadow test
			if (slot >= 0) {
				E *= PanelVisibility(slot, position + toLight, position, N);
				if (E == vec3(0.0)) continue;
			} else if (!WallFree(position.xz, position.xz + toLight.xz)) {
				continue;
			}

			// A panel is not a point: widening the highlight by the panel's apparent size keeps it from shrinking
			// to a dot on glossy surfaces (after Karis 2013)
			float alphaWide = min(1.0, alpha + 0.3 * inversesqrt(distance2));
			radiance += E * Reflectance(N, V, L, NdotL, albedo, alpha, alphaWide);
		}
	}
	return radiance;
}

// How much of the flashlight reaches a point (0 to 1), from its shadow map. Percentage-closer filtering: eight
// comparisons around the point, each one already four blended by the hardware, on a disc turned differently for
// every pixel, so that the edge is soft and its steps turn into fine noise instead of bands.
float FlashlightVisibility(vec3 position, vec3 N) {
	vec4 p = flashlightViewProjection * vec4(position + N * 0.01, 1.0);    // a centimetre off the surface
	vec3 s = p.xyz / p.w * 0.5 + 0.5;
	if (s.z >= 1.0) return 1.0;
	float angle = 6.2831853 * PixelNoise();
	mat2 turn = mat2(cos(angle), sin(angle), -sin(angle), cos(angle));
	float visible = 0.0;
	for (int i = 0; i < 8; ++i) {
		visible += texture(flashlightShadow, vec3(s.xy + turn * poissonDisc[i] * (2.0 / 1024.0), s.z));
	}
	return visible / 8.0;
}

// The light a surface sends towards the eye from the flashlight
vec3 FlashlightLighting(vec3 position, vec3 N, vec3 V, vec3 albedo, float roughness) {
	if (flashlightLight == vec3(0.0)) return vec3(0.0);
	vec3 toLight = flashlightPosition - position;
	float distance2 = dot(toLight, toLight);
	vec3 L = toLight * inversesqrt(distance2);
	float NdotL = dot(N, L);
	float beam = smoothstep(flashlightOuter, flashlightInner, dot(-L, flashlightDirection));
	if (NdotL <= 0.0 || beam <= 0.0) return vec3(0.0);
	float window = clamp(1.0 - pow(distance2 / (flashlightRange * flashlightRange), 2.0), 0.0, 1.0);
	vec3 E = flashlightLight * beam * window * window * NdotL / distance2;
	float alpha = roughness * roughness;
	return E * FlashlightVisibility(position, N) * Reflectance(N, V, L, NdotL, albedo, alpha, min(1.0, alpha + 0.02));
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

	// The panels and the flashlight; the bounced light, which comes from all around, so only its diffuse part
	// counts: albedo / pi of it (Lambert), less what nearby surfaces hide from it (ambient occlusion: it says nothing
	// about the panels, which shine straight on); and the light the surface gives off. The last two are read after
	// the panel loop, so that the GPU need not keep them in registers all through it. The bounced light is the light
	// probes', or where there are none, the light grid's stand-in.
	vec3 colour = PanelLighting(position, N, V, albedo, normalRoughness.z);
	colour += FlashlightLighting(position, N, V, albedo, normalRoughness.z);
	float toCamera = distance(position, cameraPosition);
	vec3 bounced;
	if (!giOn || !ProbeIrradiance(position, N, bounced)) bounced = bounceLight * BounceShare(position);
	vec3 indirect = albedo / PI * bounced * Occlusion(toCamera);
	if (giOnly) {
		hdrColour = vec4(indirect, 1.0);    // without the haze too, to see the bounced light far away
		return;
	}
	colour += indirect;
	colour += texture(gEmission, screenUV).rgb;

	// Haze that thickens with distance squared: clear nearby, 18% at 20 m, 55% at 40 m, 96% at 80 m,
	// so the edge of the built maze (at least 80 m away) is never seen
	float d = toCamera / hazeDistance;
	colour = mix(haze, colour, exp(-d * d));

	hdrColour = vec4(colour, 1.0);
}
