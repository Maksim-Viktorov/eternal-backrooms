#include <rt/shade.h>

#include <rt/probes.h>
#include <world/chunk_mesh.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

using namespace CellBits;

// The constants of shaders/lighting.frag, and the roughness of each material from shaders/gbuffer.frag
const float pi = 3.14159265f;
const glm::vec3 panelInCell(1.25f, 2.69f, 0.9375f);
const float panelArea = 1.25f * 0.625f;
const float lightRange = 7.0f;
const float F0 = 0.04f;
const float flashlightInner = 0.94f, flashlightOuter = 0.90f, flashlightRange = 30.0f;
const float hazeDistance = 45.0f;
const float roughness[materialCount] = { 0.7f, 0.95f, 0.9f, 0.4f, 0.8f, 0.25f, 0.12f, 0.95f, 0.05f, 0.05f, 0.6f, 0.55f, 0.75f, 0.3f, 0.5f };
const float glowRadiance = 3.0f;    // a Glowing surface gives off its colour times this, as shaders/gbuffer.frag

uint8_t ToSrgb(float c) {
	c = std::min(std::max(c, 0.0f), 1.0f);
	float s = c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
	return (uint8_t)(s * 255.0f + 0.5f);
}

float FromSrgb(float s) {
	return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
}

// What follows is shaders/lighting.frag, function by function

uint32_t WallsOf(const Scene &scene, glm::ivec2 cell) {
	const Cell *c = scene.cellAt(cell);
	return c == NULL ? 0u : c->flags & (wallWest | wallNorth);
}

bool OpenSide(const Scene &scene, glm::ivec2 a, glm::ivec2 b) {
	if (a.y == b.y) return !(WallsOf(scene, glm::ivec2(std::max(a.x, b.x), a.y)) & wallWest);
	return !(WallsOf(scene, glm::ivec2(a.x, std::max(a.y, b.y))) & wallNorth);
}

bool Open(const Scene &scene, glm::ivec2 a, glm::ivec2 b) {
	if (a.x == b.x || a.y == b.y) return OpenSide(scene, a, b);
	glm::ivec2 viaX(b.x, a.y), viaZ(a.x, b.y);
	return (OpenSide(scene, a, viaX) && OpenSide(scene, viaX, b)) || (OpenSide(scene, a, viaZ) && OpenSide(scene, viaZ, b));
}

float BounceShare(const Scene &scene, glm::vec3 position) {
	glm::ivec2 own = glm::ivec2(glm::floor(glm::vec2(position.x, position.z) / cellSize));
	glm::vec2 s = glm::vec2(position.x, position.z) / cellSize - 0.5f;
	glm::ivec2 base = glm::ivec2(glm::floor(s));
	glm::vec2 f = s - glm::vec2(base);
	float sum = 0.0f, weight = 0.0f;
	for (int j = 0; j < 2; ++j) {
		for (int i = 0; i < 2; ++i) {
			glm::ivec2 c = base + glm::ivec2(i, j);
			const Cell *cell = scene.cellAt(c);
			if (cell == NULL) continue;
			if (c != own && !Open(scene, own, c)) continue;
			float w = (i == 1 ? f.x : 1.0f - f.x) * (j == 1 ? f.y : 1.0f - f.y);
			sum += w * cell->bounce;
			weight += w;
		}
	}
	return weight > 0.0f ? sum / weight : 0.0f;
}

float DistributionGGX(float NdotH, float alpha) {
	float a2 = alpha * alpha;
	float d = NdotH * NdotH * (a2 - 1.0f) + 1.0f;
	return a2 / (pi * d * d);
}

float VisibilitySmithGGX(float NdotV, float NdotL, float alpha) {
	float a2 = alpha * alpha;
	float v = NdotL * std::sqrt(NdotV * NdotV * (1.0f - a2) + a2);
	float l = NdotV * std::sqrt(NdotL * NdotL * (1.0f - a2) + a2);
	return 0.5f / (v + l);
}

glm::vec3 Reflectance(glm::vec3 N, glm::vec3 V, glm::vec3 L, float NdotL, glm::vec3 albedo, float alpha, float alphaWide) {
	glm::vec3 H = glm::normalize(L + V);
	float F = F0 + (1.0f - F0) * std::pow(1.0f - std::max(glm::dot(V, H), 0.0f), 5.0f);
	float NdotV = std::max(glm::dot(N, V), 1e-4f);
	float specular = DistributionGGX(std::max(glm::dot(N, H), 0.0f), alphaWide) * VisibilitySmithGGX(NdotV, NdotL, alpha);
	return (1.0f - F) * albedo / pi + F * specular;
}

// The irradiance at `position`, facing N, from the panel of cell c: 0 if it does not shine there, or something hides
// it. L is the direction towards it and distance2 its distance squared. As the GPU works it out, but with a shadow ray
// where the GPU reads a panel's shadow map: hard-edged, where the GPU's are softened.
glm::vec3 PanelIrradiance(const Scene &scene, glm::ivec2 c, glm::vec3 position, glm::vec3 N, glm::vec3 &L, float &distance2) {
	const Cell *data = scene.cellAt(c);
	if (data == NULL || data->brightness <= 0.0f) return glm::vec3(0.0f);

	glm::vec3 toLight = glm::vec3(c.x * cellSize, 0.0f, c.y * cellSize) + panelInCell - position;
	distance2 = glm::dot(toLight, toLight);
	L = toLight / std::sqrt(distance2);
	float NdotL = glm::dot(N, L);
	if (NdotL <= 0.0f || L.y <= 0.0f) return glm::vec3(0.0f);

	float intensity = data->brightness * panelArea * L.y;
	float window = glm::clamp(1.0f - std::pow(distance2 / (lightRange * lightRange), 2.0f), 0.0f, 1.0f);
	glm::vec3 E = scene.panelLight * intensity * NdotL * window * window / (distance2 + 0.25f);
	if (std::max(E.r, std::max(E.g, E.b)) < 0.002f) return glm::vec3(0.0f);
	if (data->flags & shadowMap) {
		if (Blocked(scene, position + N * 0.02f, position + toLight)) return glm::vec3(0.0f);
	} else if (!WallFree(scene, glm::vec2(position.x, position.z), glm::vec2(position.x + toLight.x, position.z + toLight.z))) {
		return glm::vec3(0.0f);
	}
	return E;
}

glm::vec3 PanelLighting(const Scene &scene, glm::vec3 position, glm::vec3 N, glm::vec3 V, glm::vec3 albedo, float roughness) {
	glm::ivec2 cell = glm::ivec2(glm::floor(glm::vec2(position.x, position.z) / cellSize));
	float alpha = roughness * roughness;
	glm::vec3 radiance(0.0f);
	for (int dz = -3; dz <= 3; ++dz) {
		for (int dx = -3; dx <= 3; ++dx) {
			glm::vec3 L;
			float distance2;
			glm::vec3 E = PanelIrradiance(scene, cell + glm::ivec2(dx, dz), position, N, L, distance2);
			if (E == glm::vec3(0.0f)) continue;
			float alphaWide = std::min(1.0f, alpha + 0.3f / std::sqrt(distance2));
			radiance += E * Reflectance(N, V, L, glm::dot(N, L), albedo, alpha, alphaWide);
		}
	}
	return radiance;
}

// The light arriving at a point from all the panels around it that nothing hides, before the surface reflects any
glm::vec3 DirectIrradiance(const Scene &scene, glm::vec3 position, glm::vec3 N) {
	glm::ivec2 cell = glm::ivec2(glm::floor(glm::vec2(position.x, position.z) / cellSize));
	glm::vec3 irradiance(0.0f);
	for (int dz = -3; dz <= 3; ++dz) {
		for (int dx = -3; dx <= 3; ++dx) {
			glm::vec3 L;
			float distance2;
			irradiance += PanelIrradiance(scene, cell + glm::ivec2(dx, dz), position, N, L, distance2);
		}
	}
	return irradiance;
}

glm::vec3 FlashlightLighting(const Scene &scene, glm::vec3 position, glm::vec3 N, glm::vec3 V, glm::vec3 albedo, float roughness) {
	if (scene.flashlightLight == glm::vec3(0.0f)) return glm::vec3(0.0f);
	glm::vec3 toLight = scene.flashlightPosition - position;
	float distance2 = glm::dot(toLight, toLight);
	glm::vec3 L = toLight / std::sqrt(distance2);
	float NdotL = glm::dot(N, L);
	float beam = glm::smoothstep(flashlightOuter, flashlightInner, glm::dot(-L, scene.flashlightDirection));
	if (NdotL <= 0.0f || beam <= 0.0f) return glm::vec3(0.0f);
	float window = glm::clamp(1.0f - std::pow(distance2 / (flashlightRange * flashlightRange), 2.0f), 0.0f, 1.0f);
	glm::vec3 E = scene.flashlightLight * beam * window * window * NdotL / distance2;
	if (Blocked(scene, position + N * 0.01f, scene.flashlightPosition)) return glm::vec3(0.0f);
	float alpha = roughness * roughness;
	return E * Reflectance(N, V, L, NdotL, albedo, alpha, std::min(1.0f, alpha + 0.02f));
}

// The irradiance from the light probes, as shaders/lighting.frag reads it: from the probes of the four cells nearest
// to the point that no wall cuts off from its own cell, at both heights, weighted by how near they are and by how
// much they face the surface (as DDGI does), leaving out those not traced yet. False where none is left.
bool ProbeIrradiance(const Scene &scene, glm::vec3 position, glm::vec3 N, glm::vec3 &irradiance) {
	const ProbeField &probes = *scene.probes;
	// The cells of a point a little off the surface, so that a wall's face counts as in the cell it faces
	const glm::vec3 p = position + N * 0.1f;
	const glm::ivec2 own = glm::ivec2(glm::floor(glm::vec2(p.x, p.z) / cellSize));
	const glm::vec2 s = glm::vec2(p.x, p.z) / cellSize - 0.5f;    // in cells, from the middle of cell (0, 0)
	const glm::ivec2 base = glm::ivec2(glm::floor(s));
	const glm::vec2 f = s - glm::vec2(base);
	const float up = glm::clamp((p.y - ProbeField::height(0)) / (ProbeField::height(1) - ProbeField::height(0)), 0.0f, 1.0f);
	glm::vec3 sum(0.0f);
	float weights = 0.0f;
	for (int j = 0; j < 2; ++j) {
		for (int i = 0; i < 2; ++i) {
			const glm::ivec2 c = base + glm::ivec2(i, j);
			const glm::i64vec2 cell = scene.originCell + glm::i64vec2(c);
			if (!probes.inGrid(cell)) continue;
			if (c != own && !Open(scene, own, c)) continue;
			const float closeness = (i == 1 ? f.x : 1.0f - f.x) * (j == 1 ? f.y : 1.0f - f.y);
			for (int level = 0; level < ProbeField::levels; ++level) {
				const glm::vec3 probe((c.x + 0.5f) * cellSize, ProbeField::height(level), (c.y + 0.5f) * cellSize);
				const float facing = 0.5f * (glm::dot(glm::normalize(probe - position), N) + 1.0f);
				const glm::vec4 e = probes.sample(cell, level, N);
				const float w = closeness * (level == 1 ? up : 1.0f - up) * (facing * facing + 0.2f) * e.a;
				sum += w * glm::vec3(e);
				weights += w;
			}
		}
	}
	if (weights <= 0.0f) return false;
	irradiance = sum / weights;
	return true;
}

// A surface's colour, as shaders/gbuffer.frag records it: wet carpet is the carpet, darkened where it is wet
glm::vec3 Albedo(const MaterialTextures &textures, const Hit &hit, float footprint) {
	if (hit.material == WetCarpet) return textures.sample(Carpet, SurfaceUV(hit), footprint) * (1.0f - 0.45f * hit.wetness);
	// The palette's colours are flat: the texel at the middle of a colour's square is that colour from any distance,
	// where smaller mip levels would blend it with its neighbours
	if (hit.material == Painted || hit.material == Glossy || hit.material == Glowing) return textures.sample(hit.material, hit.uv, 0.0f);
	return textures.sample(hit.material, SurfaceUV(hit), footprint);
}

}

void MaterialTextures::build(const std::vector<Image> &layers) {
	for (int i = 0; i < 256; ++i) linear_[i] = FromSrgb(i / 255.0f);
	layers_.assign(layers.size(), std::vector<Level>());
	for (size_t i = 0; i < layers.size(); ++i) {
		const Image &image = layers[i];
		const size_t count = (size_t)image.width * image.height;
		std::vector<uint32_t> pixels(count);
		std::memcpy(pixels.data(), image.pixels.data(), count * 4);    // RGBA bytes: red is the lowest byte of each
		if (std::all_of(pixels.begin(), pixels.end(), [&](uint32_t p) { return p == pixels[0]; })) {
			layers_[i].push_back(Level{ 1, std::vector<uint32_t>(1, pixels[0]) });
			continue;
		}
		// Each level from the one before, averaging 2 x 2 texels in linear colour, as glGenerateMipmap does for sRGB
		layers_[i].push_back(Level{ image.width, pixels });
		std::vector<glm::vec3> colour(count);
		for (size_t k = 0; k < count; ++k) {
			colour[k] = glm::vec3(linear_[pixels[k] & 0xFF], linear_[(pixels[k] >> 8) & 0xFF], linear_[(pixels[k] >> 16) & 0xFF]);
		}
		for (int size = image.width / 2; size >= 1; size /= 2) {
			std::vector<glm::vec3> smaller((size_t)size * size);
			Level level{ size, std::vector<uint32_t>((size_t)size * size) };
			for (int y = 0; y < size; ++y) {
				for (int x = 0; x < size; ++x) {
					const glm::vec3 *row = &colour[(size_t)(2 * y) * (2 * size) + 2 * x];
					glm::vec3 c = (row[0] + row[1] + row[2 * size] + row[2 * size + 1]) * 0.25f;
					smaller[(size_t)y * size + x] = c;
					level.texels[(size_t)y * size + x] = ToSrgb(c.r) | (ToSrgb(c.g) << 8) | (ToSrgb(c.b) << 16) | 0xFF000000u;
				}
			}
			layers_[i].push_back(std::move(level));
			colour.swap(smaller);
		}
	}
}

glm::vec3 MaterialTextures::bilinear(const Level &level, glm::vec2 uv) const {
	// Texel centres are at (i + 0.5) / size, and the texture repeats, as GL_REPEAT does (sizes are powers of two)
	const int mask = level.size - 1;
	float x = uv.x * level.size - 0.5f, y = uv.y * level.size - 0.5f;
	float fx = std::floor(x), fy = std::floor(y);
	int x0 = (int)fx & mask, y0 = (int)fy & mask, x1 = (x0 + 1) & mask, y1 = (y0 + 1) & mask;
	float tx = x - fx, ty = y - fy;
	auto texel = [&](int i, int j) {
		uint32_t p = level.texels[(size_t)j * level.size + i];
		return glm::vec3(linear_[p & 0xFF], linear_[(p >> 8) & 0xFF], linear_[(p >> 16) & 0xFF]);
	};
	return glm::mix(glm::mix(texel(x0, y0), texel(x1, y0), tx), glm::mix(texel(x0, y1), texel(x1, y1), tx), ty);
}

glm::vec3 MaterialTextures::sample(int material, glm::vec2 uv, float footprint) const {
	// The mip level where a texel is as big as the footprint: how many texels of level 0 the footprint covers, as a power of 2
	const std::vector<Level> &levels = layers_[material];
	float lod = std::log2(std::max(footprint * levels[0].size / materialRepeat[material], 1e-6f));
	lod = std::min(std::max(lod, 0.0f), (float)(levels.size() - 1));
	int level = (int)lod;
	glm::vec3 c = bilinear(levels[level], uv);
	float f = lod - level;
	if (f > 0.0f) c = glm::mix(c, bilinear(levels[level + 1], uv), f);
	return c;
}

glm::vec3 Shade(const Scene &scene, const MaterialTextures &textures, const Hit &hit, glm::vec3 direction, float footprint) {
	const glm::vec3 albedo = Albedo(textures, hit, footprint);
	const glm::vec3 N = hit.normal, V = -direction;
	const float r = roughness[hit.material];

	// And lit as shaders/lighting.frag lights it
	glm::vec3 colour = PanelLighting(scene, hit.position, N, V, albedo, r);
	colour += FlashlightLighting(scene, hit.position, N, V, albedo, r);
	colour += albedo / pi * BouncedIrradiance(scene, hit.position, N);
	if (hit.material == PanelDiffuser) colour += scene.panelLight * scene.cellAt(hit.cell)->brightness;
	if (hit.material == Glowing) colour += glowRadiance * albedo;
	return colour;
}

glm::vec3 ShadeDiffuse(const Scene &scene, const MaterialTextures &textures, const Hit &hit, glm::vec3 direction, float footprint) {
	const glm::vec3 N = glm::dot(hit.normal, direction) > 0.0f ? -hit.normal : hit.normal;    // the side the ray came from
	const glm::vec3 albedo = Albedo(textures, hit, footprint);
	glm::vec3 colour = albedo / pi * (DirectIrradiance(scene, hit.position, N) + BouncedIrradiance(scene, hit.position, N));
	// A glowing prop's own light, which reaches the rest of the maze only this way, through the light probes (the
	// panels' light reaches it directly, so their glow is not counted here as well)
	if (hit.material == Glowing) colour += glowRadiance * albedo;
	return colour;
}

glm::vec3 BouncedIrradiance(const Scene &scene, glm::vec3 position, glm::vec3 N) {
	glm::vec3 irradiance;
	if (scene.probes != NULL && ProbeIrradiance(scene, position, N, irradiance)) return irradiance;
	return scene.bounceLight * BounceShare(scene, position);
}

const glm::vec3 hazeColour(0.23f, 0.19f, 0.085f);

glm::vec3 Hazed(glm::vec3 colour, float length) {
	float d = length / hazeDistance;
	return glm::mix(hazeColour, colour, std::exp(-d * d));
}
