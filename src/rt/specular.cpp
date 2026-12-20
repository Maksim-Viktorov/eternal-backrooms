#include <rt/specular.h>

#include <rt/trace.h>
#include <world/chunk_mesh.h>
#include <world/props.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace {

const int tileSize = 16;                                // texels of the layer along each side of a tile
const int maxBounces = 4;                               // surfaces in a row that may send a ray on: mirrors facing
                                                        // each other show 4 reflections
const int maxBouncesInside = 6;                         // the same while inside glass or water, as a ray needs two
                                                        // just to get through
const float minWeight = 0.01f;                          // a ray that would add less than this is not followed
const float mirrorReflectance = 0.9f;
const float glassIndex = 1.5f, waterIndex = 1.33f;      // refractive indices
const glm::vec3 glassAbsorption(0.9f, 0.25f, 0.45f);    // per metre: a faint sea-green tint
const glm::vec3 waterAbsorption(0.45f, 0.09f, 0.06f);   // per metre: water takes the red first
const float offset = 1e-3f;                             // metres off a surface where a ray sent on starts, so it does
                                                        // not meet that surface again
const float farthest = 200.0f;                          // metres: the camera's far plane

// The rectangle of the screen where the box [lo, hi] can show, in pixels, from the view projection. Corners behind the
// near plane do not project, so the box's edges are cut where they cross it: the rectangle is that of the corners in
// front and the cut points. False if the box is wholly outside the view.
bool ScreenRect(const glm::mat4 &viewProjection, glm::vec3 lo, glm::vec3 hi, glm::vec2 picture, glm::vec4 &rect) {
	glm::vec4 corner[8];
	for (int i = 0; i < 8; ++i) corner[i] = viewProjection * glm::vec4(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z, 1.0f);
	// In clip space the view is -w <= x, y, z <= w: wholly beyond one side, or behind the near plane, is not seen
	for (int axis = 0; axis < 3; ++axis) {
		bool allBelow = true, allAbove = true;
		for (const glm::vec4 &c : corner) {
			allBelow = allBelow && c[axis] < -c.w;
			allAbove = allAbove && c[axis] > c.w;
		}
		if (allBelow || (allAbove && axis < 2)) return false;
	}
	glm::vec2 lowest(std::numeric_limits<float>::max()), highest(-std::numeric_limits<float>::max());
	auto add = [&](glm::vec4 c) {
		glm::vec2 p = glm::vec2(c) / c.w;
		lowest = glm::min(lowest, p);
		highest = glm::max(highest, p);
	};
	for (int i = 0; i < 8; ++i) {
		float in = corner[i].z + corner[i].w;    // >= 0 in front of the near plane
		if (in >= 0.0f) add(corner[i]);
		for (int bit = 1; bit < 8; bit <<= 1) {    // the edges from this corner to the three that differ in one axis
			if (i & bit) continue;
			float other = corner[i | bit].z + corner[i | bit].w;
			if ((in >= 0.0f) != (other >= 0.0f)) add(glm::mix(corner[i], corner[i | bit], in / (in - other)));
		}
	}
	if (lowest.x > highest.x) return false;
	rect = glm::vec4((lowest * 0.5f + 0.5f) * picture, (highest * 0.5f + 0.5f) * picture);
	return true;
}

}

Specular::Specular() : pool_(JobPool::DefaultThreads()) {
	scene_.lily = std::make_shared<const TracedMesh>(MakeGlassLily());
	glGenTextures(1, &texture_);
	glBindTexture(GL_TEXTURE_2D, texture_);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

Specular::~Specular() {
	glDeleteTextures(1, &texture_);
}

void Specular::loadMaterials(const std::vector<Image> &layers) {
	textures_.build(layers);
}

glm::vec3 Specular::pixelDirection(float x, float y, int width, int height) const {
	// From the camera through the point that (x, y) shows on the far plane
	glm::vec4 p = scene_.inverseViewProjection * glm::vec4(x / width * 2.0f - 1.0f, y / height * 2.0f - 1.0f, 1.0f, 1.0f);
	return glm::normalize(glm::vec3(p) / p.w - scene_.cameraPosition);
}

void Specular::begin(int width, int height) {
	if (width != width_ || height != height_) {
		width_ = width;
		height_ = height;
		layerWidth_ = (width + 1) / 2;
		layerHeight_ = (height + 1) / 2;
		tilesX_ = (layerWidth_ + tileSize - 1) / tileSize;
		tilesY_ = (layerHeight_ + tileSize - 1) / tileSize;
		layer_.assign((size_t)layerWidth_ * layerHeight_, glm::vec4(0.0f));
		traced_.assign((size_t)tilesX_ * tilesY_, 0);
		tracedBefore_ = traced_;
		glBindTexture(GL_TEXTURE_2D, texture_);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, layerWidth_, layerHeight_, 0, GL_RGBA, GL_FLOAT, layer_.data());
	}
	begun_ = std::chrono::steady_clock::now();
	lastDone_ = begun_.time_since_epoch().count();
	raysNow_ = 0;
	const float x = width * 0.5f, y = height * 0.5f;
	coneAngle_ = std::acos(std::min(1.0f, glm::dot(pixelDirection(x, y, width, height), pixelDirection(x, y + 2.0f, width, height))));

	// The tiles where something specular can show: where the boxes round mirrors, puddles, water and lilies near the
	// camera fall on the screen, one texel wider all round for the upsample
	tracedBefore_.swap(traced_);
	std::fill(traced_.begin(), traced_.end(), 0);
	const glm::vec2 picture((float)width, (float)height);
	auto mark = [&](glm::vec3 lo, glm::vec3 hi) {
		glm::vec4 r;
		if (!ScreenRect(scene_.viewProjection, lo, hi, picture, r)) return;
		glm::ivec2 first = glm::max(glm::ivec2(glm::floor(glm::vec2(r.x, r.y) * 0.5f)) - 1, glm::ivec2(0));
		glm::ivec2 last = glm::min(glm::ivec2(glm::floor(glm::vec2(r.z, r.w) * 0.5f)) + 1, glm::ivec2(layerWidth_ - 1, layerHeight_ - 1));
		for (int ty = first.y / tileSize; ty <= last.y / tileSize; ++ty) {
			for (int tx = first.x / tileSize; tx <= last.x / tileSize; ++tx) traced_[ty * tilesX_ + tx] = 1;
		}
	};
	using namespace CellBits;
	const float w = wallThickness / 2.0f, h = ceilingHeight;
	for (int z = 0; z < Scene::size; ++z) {
		for (int x = 0; x < Scene::size; ++x) {
			const Cell &c = scene_.cells[z * Scene::size + x];
			if (c.flags & missing) continue;
			const float x0 = (scene_.corner.x + x) * cellSize, z0 = (scene_.corner.y + z) * cellSize;
			const float x1 = x0 + cellSize, z1 = z0 + cellSize;
			if (c.flags & mirrorWest) mark(glm::vec3(x0 + w, 0.0f, z0 + w), glm::vec3(x0 + w, h, z1 - w));
			if (c.flags & mirrorEast) mark(glm::vec3(x1 - w, 0.0f, z0 + w), glm::vec3(x1 - w, h, z1 - w));
			if (c.flags & mirrorNorth) mark(glm::vec3(x0 + w, 0.0f, z0 + w), glm::vec3(x1 - w, h, z0 + w));
			if (c.flags & mirrorSouth) mark(glm::vec3(x0 + w, 0.0f, z1 - w), glm::vec3(x1 - w, h, z1 - w));
			if (c.puddle >= 0) {
				const Puddle &p = scene_.puddles[c.puddle];
				const float r = glm::length(p.halfSize);    // round the blob, however it is turned
				mark(glm::vec3(p.centre.x - r, 0.0f, p.centre.y - r), glm::vec3(p.centre.x + r, 0.0f, p.centre.y + r));
			}
			if (c.flags & pool) mark(glm::vec3(x0, waterLevel, z0), glm::vec3(x1, waterLevel, z1));
			for (int i = 0; i < c.propCount; ++i) {
				const glm::vec3 &at = scene_.props[c.firstProp + i].position;
				mark(at + scene_.lily->bvh.lo(), at + scene_.lily->bvh.hi());
			}
		}
	}

	// The tiles are traced by the worker threads; those traced last frame but not now are cleared
	tracing_ = false;
	for (int t = 0; t < tilesX_ * tilesY_; ++t) {
		if (traced_[t]) {
			tracing_ = true;
			pool_.submit(JobPool::Frame, batch_, [this, t] { traceTile(t); });
		} else if (tracedBefore_[t]) {
			const int tx = t % tilesX_, ty = t / tilesX_;
			for (int j = ty * tileSize; j < std::min((ty + 1) * tileSize, layerHeight_); ++j) {
				std::fill_n(&layer_[(size_t)j * layerWidth_ + tx * tileSize], std::min(tileSize, layerWidth_ - tx * tileSize), glm::vec4(0.0f));
			}
		}
	}
}

bool Specular::finish() {
	const auto start = std::chrono::steady_clock::now();
	pool_.wait(batch_);
	waitMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
	layerMs_ = tracing_ ? std::chrono::duration<float, std::milli>(std::chrono::steady_clock::duration(lastDone_.load()) - begun_.time_since_epoch()).count() : 0.0f;
	rays_ = raysNow_;

	// Upload the rows of tiles that were traced this frame or the last (those of the last are cleared now)
	int firstRow = tilesY_, lastRow = -1;
	for (int t = 0; t < tilesX_ * tilesY_; ++t) {
		if (traced_[t] || tracedBefore_[t]) {
			firstRow = std::min(firstRow, t / tilesX_);
			lastRow = std::max(lastRow, t / tilesX_);
		}
	}
	if (lastRow >= firstRow) {
		const int y0 = firstRow * tileSize, y1 = std::min((lastRow + 1) * tileSize, layerHeight_);
		glBindTexture(GL_TEXTURE_2D, texture_);
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, y0, layerWidth_, y1 - y0, GL_RGBA, GL_FLOAT, &layer_[(size_t)y0 * layerWidth_]);
	}
	return tracing_;
}

void Specular::traceTile(int tile) {
	const uint64_t raysBefore = RaysTraced();
	const int tx = tile % tilesX_, ty = tile / tilesX_;
	for (int j = ty * tileSize; j < std::min((ty + 1) * tileSize, layerHeight_); ++j) {
		for (int i = tx * tileSize; i < std::min((tx + 1) * tileSize, layerWidth_); ++i) {
			glm::vec4 &texel = layer_[(size_t)j * layerWidth_ + i];
			texel = glm::vec4(0.0f);
			// The ray from the camera through the middle of the pixel the texel stands for
			const Ray ray = MakeRay(scene_.cameraPosition, pixelDirection(2.0f * i + 0.5f, 2.0f * j + 0.5f, width_, height_));
			Hit hit;
			if (!Trace(scene_, ray, 0.0f, farthest, hit)) continue;
			Class kind;
			glm::vec3 colour;
			switch (hit.material) {
			case Mirror:
			case Glass:
			case Water:
				kind = hit.material == Mirror ? MirrorClass : hit.material == Glass ? GlassClass : WaterClass;
				colour = outgoing(hit, ray.direction, hit.t, 1.0f, 0, Medium::Air);
				break;
			case WetCarpet: {
				if (hit.wetness <= 0.0f) continue;
				// Only what the wet film reflects: shaders/specular_blend.frag lays it over the carpet by its Fresnel share
				kind = WetClass;
				const Ray reflected = MakeRay(hit.position + hit.faceNormal * offset, glm::reflect(ray.direction, hit.normal));
				colour = incoming(reflected, hit.t, 1.0f, 1, Medium::Air);
				break;
			}
			default:
				continue;
			}
			texel = glm::vec4(colour, kind * 1000.0f + hit.t);
		}
	}
	raysNow_ += RaysTraced() - raysBefore;
	const int64_t done = std::chrono::steady_clock::now().time_since_epoch().count();
	int64_t seen = lastDone_.load();
	while (done > seen && !lastDone_.compare_exchange_weak(seen, done)) {}
}

// The light arriving along the ray, which has come `travelled` metres from the camera through `medium`, sent on by
// `bounces` surfaces, and counts for `weight` of what the camera sees
glm::vec3 Specular::incoming(const Ray &ray, float travelled, float weight, int bounces, Medium medium) const {
	Hit hit;
	if (!Trace(scene_, ray, 0.0f, farthest, hit)) return hazeColour;
	glm::vec3 colour = outgoing(hit, ray.direction, travelled + hit.t, weight, bounces, medium);
	if (medium == Medium::Glass) colour *= glm::exp(-glassAbsorption * hit.t);
	if (medium == Medium::Water) colour *= glm::exp(-waterAbsorption * hit.t);
	return colour;
}

// The light leaving the surface at `hit` back along the ray that met it, which went along `direction`
glm::vec3 Specular::outgoing(const Hit &hit, glm::vec3 direction, float travelled, float weight, int bounces, Medium medium) const {
	if (bounces < (medium == Medium::Air ? maxBounces : maxBouncesInside)) {
		if (hit.material == Mirror && weight * mirrorReflectance >= minWeight) {
			const Ray reflected = MakeRay(hit.position + hit.faceNormal * offset, glm::reflect(direction, hit.normal));
			return mirrorReflectance * incoming(reflected, travelled, weight * mirrorReflectance, bounces + 1, medium);
		}
		if (hit.material == Glass || hit.material == Water) return dielectric(hit, direction, travelled, weight, bounces, medium);
	}
	// Anything else, or the end of the rays: shaded as the GPU shades it, and seen through the haze over the whole way.
	// The texel's cone of rays has widened over that way; its footprint is stretched by the slant, as in renderDirect.
	const float slant = std::max(std::fabs(glm::dot(hit.normal, direction)), 0.01f);
	return Hazed(Shade(scene_, textures_, hit, direction, coneAngle_ * travelled / std::sqrt(slant)), travelled);
}

// Where a ray meets glass or water, part of the light is reflected and the rest refracted, by Snell's law, into the
// other side; how much of each, Fresnel's equations say (Schlick 1994). From the denser side at a steep enough angle,
// none gets through: all of it is reflected (total internal reflection).
glm::vec3 Specular::dielectric(const Hit &hit, glm::vec3 direction, float travelled, float weight, int bounces, Medium medium) const {
	const bool glass = hit.material == Glass;
	const float n = glass ? glassIndex : waterIndex;
	const bool entering = glm::dot(direction, hit.faceNormal) < 0.0f;
	glm::vec3 N = entering ? hit.normal : -hit.normal;    // facing back along the ray
	if (glm::dot(N, direction) >= 0.0f) N = entering ? hit.faceNormal : -hit.faceNormal;    // a smooth normal turned too far
	const glm::vec3 back = (entering ? hit.faceNormal : -hit.faceNormal) * offset;    // towards where the ray came from
	const float eta = entering ? 1.0f / n : n;            // the ratio of the indices, from this side to the other
	const float cosI = -glm::dot(direction, N);
	const float sin2T = eta * eta * (1.0f - cosI * cosI);
	const Ray reflected = MakeRay(hit.position + back, glm::reflect(direction, N));
	if (sin2T >= 1.0f) return incoming(reflected, travelled, weight, bounces + 1, medium);

	// Schlick's approximation takes the angle on the less dense side: inside, that of the refracted ray
	const float cosT = std::sqrt(1.0f - sin2T);
	const float F0 = (n - 1.0f) * (n - 1.0f) / ((n + 1.0f) * (n + 1.0f));
	const float F = F0 + (1.0f - F0) * std::pow(1.0f - (entering ? cosI : cosT), 5.0f);
	glm::vec3 colour(0.0f);
	if (weight * F >= minWeight) colour += F * incoming(reflected, travelled, weight * F, bounces + 1, medium);
	if (weight * (1.0f - F) >= minWeight) {
		const Ray refracted = MakeRay(hit.position - back, glm::normalize(eta * direction + (eta * cosI - cosT) * N));
		const Medium beyond = entering ? (glass ? Medium::Glass : Medium::Water) : Medium::Air;
		colour += (1.0f - F) * incoming(refracted, travelled, weight * (1.0f - F), bounces + 1, beyond);
	}
	return colour;
}

void Specular::renderDirect(int width, int height, std::vector<glm::vec3> &pixels) {
	pixels.assign((size_t)width * height, glm::vec3(0.0f));
	// How wide a pixel looks from the camera, in radians: a ray's cone widens by this much per metre
	const float x = width * 0.5f, y = height * 0.5f;
	const float pixelAngle = std::acos(std::min(1.0f, glm::dot(pixelDirection(x, y, width, height), pixelDirection(x, y + 1.0f, width, height))));

	JobPool::Batch batch;
	const int rowsPerJob = 8;
	for (int first = 0; first < height; first += rowsPerJob) {
		pool_.submit(JobPool::Frame, batch, [&, first] {
			for (int y = first; y < std::min(first + rowsPerJob, height); ++y) {
				for (int x = 0; x < width; ++x) {
					const Ray ray = MakeRay(scene_.cameraPosition, pixelDirection(x + 0.5f, y + 0.5f, width, height));
					Hit hit;
					glm::vec3 colour = hazeColour;    // what a ray that meets nothing sees, as the GPU's empty pixels
					if (Trace(scene_, ray, 0.0f, farthest, hit)) {
						// The pixel's footprint on the surface: the cone's width there, stretched by the slant, which a
						// square root shares between the two directions (the GPU filters textures anisotropically)
						float slant = std::max(std::fabs(glm::dot(hit.normal, ray.direction)), 0.01f);
						colour = Hazed(Shade(scene_, textures_, hit, ray.direction, pixelAngle * hit.t / std::sqrt(slant)), hit.t);
					}
					pixels[(size_t)y * width + x] = colour;
				}
			}
		});
	}
	pool_.wait(batch);
}
