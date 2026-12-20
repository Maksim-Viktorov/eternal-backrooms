#include <rt/probes.h>

#include <rt/trace.h>
#include <world/chunk.h>
#include <world/chunk_mesh.h>
#include <world/hash.h>

#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {

const float pi = 3.14159265f;
const float hysteresis = 0.85f;      // how much of its old light a probe keeps at each update, which averages out
                                     // the noise of its few rays: after a change of light, 7 updates take it two
                                     // thirds of the way (1 - 0.85^7 = 0.68)
const float farthest = 60.0f;        // metres a probe's ray may go
const float rayAngle = 0.44f;        // radians between neighbouring rays (4 pi shared by 64), for the textures' detail
const float offset = 1e-3f;          // metres off a surface for the next ray, as in rt/specular.cpp
const float mirrorReflectance = 0.9f;

glm::vec2 SignNotZero(glm::vec2 v) {
	return glm::vec2(v.x >= 0.0f ? 1.0f : -1.0f, v.y >= 0.0f ? 1.0f : -1.0f);
}

// Where a probe's map sits in the atlas: its corner, in texels
glm::ivec2 BlockOf(int index) {
	const int level = index / (ProbeField::size * ProbeField::size), place = index % (ProbeField::size * ProbeField::size);
	return glm::ivec2(place % ProbeField::size, level * ProbeField::size + place / ProbeField::size) * ProbeField::mapSize;
}

}

glm::vec2 OctahedralEncode(glm::vec3 n) {
	glm::vec2 e = glm::vec2(n.x, n.y) / (std::fabs(n.x) + std::fabs(n.y) + std::fabs(n.z));
	if (n.z < 0.0f) e = (1.0f - glm::abs(glm::vec2(e.y, e.x))) * SignNotZero(e);
	return e;
}

glm::vec3 OctahedralDecode(glm::vec2 e) {
	glm::vec3 n(e.x, e.y, 1.0f - std::fabs(e.x) - std::fabs(e.y));
	if (n.z < 0.0f) {
		const glm::vec2 folded = (1.0f - glm::abs(glm::vec2(e.y, e.x))) * SignNotZero(e);
		n.x = folded.x;
		n.y = folded.y;
	}
	return glm::normalize(n);
}

ProbeField::ProbeField(JobPool &pool, const MaterialTextures &textures)
	: pool_(pool), textures_(textures), cells_(size * size), updateCount_(count, 0),
	  atlas_((size_t)atlasWidth * atlasHeight, glm::vec4(0.0f)), results_(batchSize) {
	// The rays: points spread evenly over the sphere, from pole to pole in equal steps of height, each a turn of the
	// golden angle round from the last (spherical Fibonacci points, Keinert et al. 2015)
	for (int i = 0; i < rays; ++i) {
		const float z = 1.0f - (2.0f * i + 1.0f) / rays;
		const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
		const float angle = 2.0f * pi * std::fmod(i * 0.618034f, 1.0f);
		spiral_[i] = glm::vec3(r * std::cos(angle), r * std::sin(angle), z);
	}
	// The direction of each texel of a map: the middle of its square, unfolded
	for (int j = 0; j < interior; ++j) {
		for (int i = 0; i < interior; ++i) {
			directions_[j * interior + i] = OctahedralDecode((glm::vec2(i, j) + 0.5f) / (float)interior * 2.0f - 1.0f);
		}
	}
}

ProbeField::~ProbeField() {
	wait();
}

void ProbeField::wait() {
	if (tracing_) pool_.wait(batch_);
}

void ProbeField::update(const Scene &scene, uint64_t seed) {
	if (tracing_) {
		if (!batch_.done()) return;    // still tracing: look again next frame
		takeResults();
		tracing_ = false;
	}

	// A new maze: no probe's light holds any more
	if (!started_ || seed != seed_) {
		std::fill(cells_.begin(), cells_.end(), glm::i64vec2(std::numeric_limits<int64_t>::min()));
		seed_ = seed;
		started_ = true;
	}
	const glm::vec2 camera = glm::floor(glm::vec2(scene.cameraPosition.x, scene.cameraPosition.z) / cellSize);
	follow(scene.originCell + glm::i64vec2(glm::ivec2(camera)));

	// The next batch, traced in the light of this field as it is now
	scene_ = scene;
	scene_.probes = this;
	batchStart_ = nextStart_;
	nextStart_ = (nextStart_ + batchSize) % count;
	for (int i = 0; i < batchSize; ++i) {
		pool_.submit(JobPool::Background, batch_, [this, i] { traceProbe(batchStart_ + i, results_[i]); });
	}
	tracing_ = true;
}

void ProbeField::follow(glm::i64vec2 centre) {
	corner_ = centre - glm::i64vec2(size / 2);
	for (int z = 0; z < size; ++z) {
		for (int x = 0; x < size; ++x) {
			// The cell of the grid that wraps round to this place: the one whose coordinates are x and z, mod size
			const glm::i64vec2 cell(corner_.x + ((x - corner_.x) & (size - 1)), corner_.y + ((z - corner_.y) & (size - 1)));
			glm::i64vec2 &held = cells_[z * size + x];
			if (held == cell) continue;
			held = cell;
			for (int level = 0; level < levels; ++level) forget((level * size + z) * size + x);
		}
	}
}

void ProbeField::traceProbe(int index, Result &result) const {
	result.traced = false;
	const int level = index / (size * size);
	const glm::i64vec2 cell = cells_[index % (size * size)];
	const glm::ivec2 local = glm::ivec2(cell - scene_.originCell);
	const Cell *data = scene_.cellAt(local);
	if (data == NULL || (data->flags & CellBits::missing)) return;    // its chunk is not loaded yet
	const glm::vec3 origin((local.x + 0.5f) * cellSize, height(level), (local.y + 0.5f) * cellSize);

	// The rays' turn: a rotation chosen at random (Shoemake 1992), the same for the same probe and update
	Rng rng(Mix64(Mix64(Mix64(seed_ ^ (uint64_t)cell.x) ^ (uint64_t)cell.y) ^ ((uint64_t)updateCount_[index] << 1 | (uint64_t)level)));
	const float u = HashToUnit(rng.next()), a = 2.0f * pi * HashToUnit(rng.next()), b = 2.0f * pi * HashToUnit(rng.next());
	const glm::mat3 turn = glm::mat3_cast(glm::quat(std::sqrt(u) * std::cos(b), std::sqrt(1.0f - u) * std::sin(a),
		std::sqrt(1.0f - u) * std::cos(a), std::sqrt(u) * std::sin(b)));

	const uint64_t raysBefore = RaysTraced();
	glm::vec3 direction[rays], light[rays];
	for (int i = 0; i < rays; ++i) {
		direction[i] = turn * spiral_[i];
		light[i] = incoming(origin, direction[i]);
	}
	// The irradiance from each texel's direction: the rays' light weighted by the cosine of their angle to it,
	// as a share of all the weights, times pi (what a surface facing that way gets from light that is the same
	// all round)
	for (int t = 0; t < interior * interior; ++t) {
		glm::vec3 sum(0.0f);
		float weights = 0.0f;
		for (int i = 0; i < rays; ++i) {
			const float w = glm::dot(directions_[t], direction[i]);
			if (w <= 0.0f) continue;
			sum += w * light[i];
			weights += w;
		}
		result.irradiance[t] = weights > 0.0f ? pi * sum / weights : glm::vec3(0.0f);
	}
	result.raysTraced = RaysTraced() - raysBefore;
	result.traced = true;
}

// The light arriving at `origin` along the ray from it in `direction`: through water and glass as though they were
// not there (they hardly change the light that bounces around), and off a mirror once
glm::vec3 ProbeField::incoming(glm::vec3 origin, glm::vec3 direction) const {
	Ray ray = MakeRay(origin, direction);
	float tMin = 0.0f, travelled = 0.0f, weight = 1.0f;
	bool reflected = false;
	Hit hit;
	for (int i = 0; i < 4; ++i) {
		if (!Trace(scene_, ray, tMin, farthest - travelled, hit)) return glm::vec3(0.0f);
		if (hit.material == Water || hit.material == Glass) {
			tMin = hit.t + offset;
		} else if (hit.material == Mirror && !reflected) {
			reflected = true;
			weight *= mirrorReflectance;
			travelled += hit.t;
			ray = MakeRay(hit.position + hit.faceNormal * offset, glm::reflect(ray.direction, hit.normal));
			tMin = 0.0f;
		} else {
			return weight * ShadeDiffuse(scene_, textures_, hit, ray.direction, rayAngle * (travelled + hit.t));
		}
	}
	return glm::vec3(0.0f);
}

void ProbeField::takeResults() {
	for (int i = 0; i < batchSize; ++i) {
		const Result &result = results_[i];
		if (!result.traced) continue;
		const int index = batchStart_ + i;
		const glm::ivec2 block = BlockOf(index);
		const bool fresh = atlas_[(size_t)block.y * atlasWidth + block.x].a == 0.0f;    // nothing to mix with
		glm::vec3 irradiance[interior * interior];
		for (int j = 0; j < interior; ++j) {
			for (int k = 0; k < interior; ++k) {
				const glm::vec3 old(atlas_[(size_t)(block.y + 1 + j) * atlasWidth + block.x + 1 + k]);
				irradiance[j * interior + k] = fresh ? result.irradiance[j * interior + k] : glm::mix(result.irradiance[j * interior + k], old, hysteresis);
			}
		}
		store(index, irradiance);
		++updateCount_[index];
		++updates_;
		rays_ += result.raysTraced;
	}
}

void ProbeField::store(int index, const glm::vec3 *irradiance) {
	const glm::ivec2 block = BlockOf(index);
	auto at = [&](int x, int y) -> glm::vec4 & { return atlas_[(size_t)(block.y + y) * atlasWidth + block.x + x]; };
	for (int j = 0; j < interior; ++j) {
		for (int i = 0; i < interior; ++i) at(i + 1, j + 1) = glm::vec4(irradiance[j * interior + i], 1.0f);
	}
	// The border: each edge from the row or column just inside it, mirrored, as the map folds there (a point just
	// past the edge at x is the point just inside it at -x); each corner from the opposite corner inside, as all
	// four corners are the same direction
	const int n = mapSize - 1;
	for (int k = 1; k < n; ++k) {
		at(k, 0) = at(n - k, 1);
		at(k, n) = at(n - k, n - 1);
		at(0, k) = at(1, n - k);
		at(n, k) = at(n - 1, n - k);
	}
	at(0, 0) = at(n - 1, n - 1);
	at(n, 0) = at(1, n - 1);
	at(0, n) = at(n - 1, 1);
	at(n, n) = at(1, 1);
	changed(index);
}

void ProbeField::forget(int index) {
	const glm::ivec2 block = BlockOf(index);
	for (int y = 0; y < mapSize; ++y) {
		std::fill_n(&atlas_[(size_t)(block.y + y) * atlasWidth + block.x], mapSize, glm::vec4(0.0f));
	}
	changed(index);
}

void ProbeField::changed(int index) {
	const int first = BlockOf(index).y, last = first + mapSize;
	if (changedLast_ <= changedFirst_) {
		changedFirst_ = first;
		changedLast_ = last;
	} else {
		changedFirst_ = std::min(changedFirst_, first);
		changedLast_ = std::max(changedLast_, last);
	}
}

void ProbeField::takeChangedRows(int &first, int &last) {
	first = changedFirst_;
	last = changedLast_;
	changedFirst_ = changedLast_ = 0;
}

glm::vec4 ProbeField::sample(glm::i64vec2 cell, int level, glm::vec3 N) const {
	const int x = (int)(cell.x & (size - 1)), z = (int)(cell.y & (size - 1));
	const glm::ivec2 block = BlockOf((level * size + z) * size + x);
	// Where the direction falls in the map, in texels from the block's corner (the border is the first texel), and
	// the four texels whose middles are round it
	const glm::vec2 p = glm::vec2(block) + 1.0f + (OctahedralEncode(N) * 0.5f + 0.5f) * (float)interior - 0.5f;
	const glm::ivec2 t = glm::ivec2(glm::floor(p));
	const glm::vec2 f = p - glm::vec2(t);
	auto texel = [&](int i, int j) { return atlas_[(size_t)j * atlasWidth + i]; };
	return glm::mix(glm::mix(texel(t.x, t.y), texel(t.x + 1, t.y), f.x), glm::mix(texel(t.x, t.y + 1), texel(t.x + 1, t.y + 1), f.x), f.y);
}
