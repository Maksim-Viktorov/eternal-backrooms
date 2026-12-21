#include <creatures/plants.h>

#include <world/props.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>

namespace {

const float pi = 3.14159265f;
const glm::vec3 down(0.0f, -1.0f, 0.0f);

// The smallest turn that takes the unit vector `from` to the unit vector `to`
glm::quat Between(glm::vec3 from, glm::vec3 to) {
	const float c = glm::clamp(glm::dot(from, to), -1.0f, 1.0f);
	glm::vec3 axis = glm::cross(from, to);
	const float s = glm::length(axis);
	if (s < 1e-7f) {
		if (c > 0.0f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
		// Opposite ways: half a turn about any axis square to them
		axis = glm::cross(from, std::fabs(from.x) < 0.9f ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f));
		return glm::angleAxis(pi, glm::normalize(axis));
	}
	return glm::angleAxis(std::atan2(s, c), axis / s);
}

SkinnedVertex Vertex(glm::vec3 position, glm::vec3 normal, glm::vec2 uv, int bone) {
	SkinnedVertex v = {};
	v.position = position;
	v.normal = normal;
	v.uv = uv;
	v.joints[0] = (uint8_t)bone;
	v.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
	return v;
}

// An ellipsoid round `centre`, its three radii the columns of `axes` (a turn times lengths, so that it keeps its
// handedness), in one colour of the palette, following one bone; its triangles counter-clockwise seen from outside
void AddEllipsoid(PlantMesh &mesh, glm::vec3 centre, const glm::mat3 &axes, Paint paint, int bone) {
	const int rings = 8, sides = 12;
	const glm::mat3 normals = glm::transpose(glm::inverse(axes));
	const glm::vec2 uv = PaintUV(paint);
	const uint32_t first = (uint32_t)mesh.vertices.size();
	auto add = [&](glm::vec3 u) { mesh.vertices.push_back(Vertex(centre + axes * u, glm::normalize(normals * u), uv, bone)); };
	add(glm::vec3(0.0f, -1.0f, 0.0f));    // the bottom pole
	for (int i = 1; i < rings; ++i) {
		const float latitude = pi * ((float)i / rings - 0.5f);
		for (int j = 0; j < sides; ++j) {
			const float longitude = 2.0f * pi * j / sides;
			add(glm::vec3(std::cos(latitude) * std::cos(longitude), std::sin(latitude), std::cos(latitude) * std::sin(longitude)));
		}
	}
	add(glm::vec3(0.0f, 1.0f, 0.0f));    // the top pole
	const uint32_t top = (uint32_t)mesh.vertices.size() - 1;
	auto at = [&](int ring, int side) { return first + 1 + (uint32_t)((ring - 1) * sides + (side % sides)); };
	for (int j = 0; j < sides; ++j) {
		mesh.indices.insert(mesh.indices.end(), { first, at(1, j), at(1, j + 1) });
		mesh.indices.insert(mesh.indices.end(), { top, at(rings - 1, j + 1), at(rings - 1, j) });
		for (int i = 1; i + 1 < rings; ++i) {
			// Up the sphere from (i, j): going up then round is counter-clockwise seen from outside
			mesh.indices.insert(mesh.indices.end(), { at(i, j), at(i + 1, j), at(i, j + 1) });
			mesh.indices.insert(mesh.indices.end(), { at(i, j + 1), at(i + 1, j), at(i + 1, j + 1) });
		}
	}
}

// Axes for AddEllipsoid: radii a, b and c along the unit vectors x, y and x cross y
glm::mat3 Axes(glm::vec3 x, glm::vec3 y, float a, float b, float c) {
	return glm::mat3(x * a, y * b, glm::cross(x, y) * c);
}

glm::mat4 TurnY(float angle) {
	return glm::rotate(glm::mat4(1.0f), angle, glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::mat4 TurnX(float angle) {
	return glm::rotate(glm::mat4(1.0f), angle, glm::vec3(1.0f, 0.0f, 0.0f));
}

}

// ---- Tendril

Tendril::Tendril() {
	for (glm::vec3 &d : directions_) d = down;
}

glm::vec3 Tendril::joint(int i) const {
	glm::vec3 p(0.0f);
	for (int k = 0; k < i; ++k) p += boneLength * directions_[k];
	return p;
}

glm::vec3 Tendril::direction(int i) const {
	return directions_[i];
}

void Tendril::reach(glm::vec3 target, int sweeps) {
	for (int sweep = 0; sweep < sweeps; ++sweep) {
		for (int i = bones - 1; i >= 0; --i) {
			const glm::vec3 p = joint(i);
			const glm::vec3 toTip = joint(bones) - p, toTarget = target - p;
			if (glm::length(toTip) < 1e-6f || glm::length(toTarget) < 1e-6f) continue;
			// Swing bone i, and the bones below it with it, to point the tip at the target
			const glm::quat swing = Between(glm::normalize(toTip), glm::normalize(toTarget));
			for (int k = i; k < bones; ++k) directions_[k] = glm::normalize(swing * directions_[k]);
			// Then back, if it bends too far from the bone above it, to the edge of the cone it may bend in
			const glm::vec3 above = i == 0 ? down : directions_[i - 1];
			if (glm::dot(above, directions_[i]) >= std::cos(maxBend)) continue;
			glm::vec3 axis = glm::cross(above, directions_[i]);
			if (glm::length(axis) < 1e-6f) axis = glm::cross(above, std::fabs(above.x) < 0.9f ? glm::vec3(1, 0, 0) : glm::vec3(0, 0, 1));
			const glm::vec3 edge = glm::angleAxis(maxBend, glm::normalize(axis)) * above;
			const glm::quat back = Between(directions_[i], edge);
			for (int k = i; k < bones; ++k) directions_[k] = glm::normalize(back * directions_[k]);
		}
	}
}

std::vector<glm::mat4> Tendril::skinning() const {
	std::vector<glm::mat4> matrices;
	glm::quat frame(1.0f, 0.0f, 0.0f, 0.0f);    // bone i's turn from hanging straight down
	glm::vec3 above = down, p(0.0f);
	for (int i = 0; i < bones; ++i) {
		frame = glm::normalize(Between(above, directions_[i]) * frame);
		// In the bind pose bone i begins at (0, -i boneLength, 0) and points straight down
		matrices.push_back(glm::translate(glm::mat4(1.0f), p) * glm::mat4_cast(frame)
			* glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, i * boneLength, 0.0f)));
		p += boneLength * directions_[i];
		above = directions_[i];
	}
	return matrices;
}

PlantMesh Tendril::MakeMesh() {
	PlantMesh mesh;
	const int rings = bones * ringsPerBone;    // the last a quarter of a bone above the tip
	for (int j = 0; j < rings; ++j) {
		const float s = (float)j / ringsPerBone;    // how many bones down
		const float radius = 0.042f * std::pow(1.0f - s / bones, 0.6f) + 0.003f;
		// A ring follows the nearest joint's two bones, half and half at the joint, wholly one bone at its middle
		const int k = (int)std::floor(s + 0.5f);
		const float t = s - k;
		for (int a = 0; a < sides; ++a) {
			const float angle = 2.0f * pi * a / sides;
			const glm::vec3 out(std::cos(angle), 0.0f, std::sin(angle));
			SkinnedVertex v = Vertex(out * radius + glm::vec3(0.0f, -s * boneLength, 0.0f), out, glm::vec2(0.0f), std::min(k, bones - 1));
			if (k > 0 && k < bones) {
				v.joints[0] = (uint8_t)(k - 1);
				v.joints[1] = (uint8_t)k;
				v.weights = glm::vec4(0.5f - t, 0.5f + t, 0.0f, 0.0f);
			}
			mesh.vertices.push_back(v);
		}
	}
	mesh.vertices.push_back(Vertex(glm::vec3(0.0f, -bones * boneLength, 0.0f), down, glm::vec2(0.0f), bones - 1));    // the tip
	const uint32_t tip = (uint32_t)mesh.vertices.size() - 1;
	for (int j = 0; j < rings; ++j) {
		for (int a = 0; a < sides; ++a) {
			const uint32_t p = (uint32_t)(j * sides + a), q = (uint32_t)(j * sides + (a + 1) % sides);
			if (j + 1 < rings) {
				// Round the ring, then down: counter-clockwise seen from outside
				mesh.indices.insert(mesh.indices.end(), { p, q, p + sides });
				mesh.indices.insert(mesh.indices.end(), { q, q + sides, p + sides });
			} else {
				mesh.indices.insert(mesh.indices.end(), { p, q, tip });
			}
		}
	}
	return mesh;
}

// ---- Watcher bloom

WatcherBloom::WatcherBloom(float yaw) : yaw_(yaw), nod_(0.9f) {}

void WatcherBloom::update(glm::vec3 target, bool awake, float time, float dt) {
	float wantYaw = yaw_, wantLean = 0.0f, wantNod = 0.9f + 0.1f * std::sin(0.5f * time);    // dozing, head hung
	if (awake) {
		wantYaw = std::atan2(target.x, target.z);
		wantLean = 0.12f;
		// The target seen from the bloom turned to face it: z ahead, y up. The nod that points the eye at it, found in
		// a few rounds, as the eye moves when the head tilts.
		const glm::vec3 seen = glm::vec3(TurnY(-wantYaw) * glm::vec4(target, 1.0f));
		const glm::vec3 joint = glm::vec3(TurnX(wantLean) * glm::vec4(0.0f, stalkSplit, 0.0f, 1.0f));
		wantNod = nod_;
		for (int round = 0; round < 4; ++round) {
			const glm::vec3 eye = joint + glm::vec3(TurnX(wantLean + wantNod) * glm::vec4(0.0f, headHeight - stalkSplit, 0.02f, 0.0f));
			wantNod = std::atan2(-(seen.y - eye.y), seen.z - eye.z) - wantLean;    // the gaze is (0, -sin, cos) of the tilt
		}
		wantNod = glm::clamp(wantNod, -0.7f, 1.0f);
	}
	const float step = turnRate * dt;
	float turn = wantYaw - yaw_;
	turn -= 2.0f * pi * std::floor((turn + pi) / (2.0f * pi));    // the short way round
	yaw_ += glm::clamp(turn, -step, step);
	lean_ += glm::clamp(wantLean - lean_, -0.3f * step, 0.3f * step);
	nod_ += glm::clamp(wantNod - nod_, -step, step);
}

std::vector<glm::mat4> WatcherBloom::skinning() const {
	const glm::mat4 lower = TurnY(yaw_) * TurnX(lean_);
	const glm::vec3 joint = glm::vec3(lower * glm::vec4(0.0f, stalkSplit, 0.0f, 1.0f));
	const glm::mat4 upper = glm::translate(glm::mat4(1.0f), joint) * TurnY(yaw_) * TurnX(lean_ + nod_)
		* glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, -stalkSplit, 0.0f));
	return { lower, upper };
}

glm::vec3 WatcherBloom::eye() const {
	return glm::vec3(skinning()[1] * glm::vec4(0.0f, headHeight, 0.02f, 1.0f));
}

glm::vec3 WatcherBloom::gaze() const {
	return glm::normalize(glm::vec3(skinning()[1] * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f)));
}

PlantMesh WatcherBloom::MakeBody() {
	PlantMesh mesh;
	// The stalk: a tube, wholly the lower bone's below 0.5 m and the upper's above 0.7 m, blended between
	const int rings = 12, sides = 8;
	const float top = headHeight - 0.03f;
	const glm::vec2 green = PaintUV(LeafGreen);
	for (int j = 0; j <= rings; ++j) {
		const float y = top * j / rings, radius = 0.018f - 0.006f * j / rings;
		const float upper = glm::clamp((y - (stalkSplit - 0.1f)) / 0.2f, 0.0f, 1.0f);
		for (int a = 0; a < sides; ++a) {
			const float angle = 2.0f * pi * a / sides;
			const glm::vec3 out(std::cos(angle), 0.0f, std::sin(angle));
			SkinnedVertex v = Vertex(out * radius + glm::vec3(0.0f, y, 0.0f), out, green, 0);
			v.joints[1] = 1;
			v.weights = glm::vec4(1.0f - upper, upper, 0.0f, 0.0f);
			mesh.vertices.push_back(v);
		}
	}
	for (int j = 0; j < rings; ++j) {
		for (int a = 0; a < sides; ++a) {
			const uint32_t p = (uint32_t)(j * sides + a), q = (uint32_t)(j * sides + (a + 1) % sides);
			// Up, then round: counter-clockwise seen from outside
			mesh.indices.insert(mesh.indices.end(), { p, p + sides, q });
			mesh.indices.insert(mesh.indices.end(), { q, p + sides, q + sides });
		}
	}
	// Two leaves on the stalk, reaching out and up
	for (int k = 0; k < 2; ++k) {
		const float angle = k == 0 ? 0.6f : 0.6f + pi, y = k == 0 ? 0.28f : 0.42f;
		const glm::vec3 along = glm::normalize(glm::vec3(std::cos(angle), 0.55f, std::sin(angle)));
		const glm::vec3 across = glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), along));
		AddEllipsoid(mesh, glm::vec3(0.0f, y, 0.0f) + along * 0.1f, Axes(across, along, 0.035f, 0.11f, 0.005f), LeafGreen, 0);
	}
	// The flower: a green cup behind the eye, and seven violet petals round it, their tips leaning forwards
	const glm::vec3 head(0.0f, headHeight, 0.0f);
	AddEllipsoid(mesh, head - glm::vec3(0.0f, 0.0f, 0.015f), Axes(glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), 0.05f, 0.05f, 0.04f), LeafGreen, 1);
	for (int k = 0; k < 7; ++k) {
		const float angle = 2.0f * pi * k / 7;
		const glm::vec3 radial(std::sin(angle), std::cos(angle), 0.0f), tangent(std::cos(angle), -std::sin(angle), 0.0f);
		const glm::vec3 along = glm::normalize(radial * std::cos(0.45f) + glm::vec3(0.0f, 0.0f, 1.0f) * std::sin(0.45f));
		AddEllipsoid(mesh, head + radial * 0.075f + glm::vec3(0.0f, 0.0f, 0.03f), Axes(tangent, along, 0.034f, 0.07f, 0.008f), PetalViolet, 1);
	}
	return mesh;
}

PlantMesh WatcherBloom::MakeEye() {
	PlantMesh mesh;
	const glm::vec3 head(0.0f, headHeight, 0.0f);
	AddEllipsoid(mesh, head + glm::vec3(0.0f, 0.0f, 0.02f), Axes(glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), 0.048f, 0.048f, 0.048f), GlowWarm, 1);
	// The pupil, standing 6 mm out of the eye; black, so it gives off almost nothing
	AddEllipsoid(mesh, head + glm::vec3(0.0f, 0.0f, 0.066f), Axes(glm::vec3(1, 0, 0), glm::vec3(0, 1, 0), 0.02f, 0.02f, 0.008f), BlackPlastic, 1);
	return mesh;
}

// ---- The plants near the player

void Plants::update(const Maze &maze, glm::vec3 eye, float time, float dt) {
	for (auto &entry : living_) entry.second.seen = false;
	posed_.clear();
	bones_.clear();
	const glm::vec2 eyeXZ(eye.x, eye.z);
	const glm::ivec2 eyeChunk = glm::ivec2(glm::floor(eyeXZ / chunkSize));
	for (int dz = -1; dz <= 1; ++dz) {
		for (int dx = -1; dx <= 1; ++dx) {
			const glm::ivec2 chunk = eyeChunk + glm::ivec2(dx, dz);
			const ChunkLayout *layout = maze.layout(chunk);
			if (layout == NULL) continue;
			for (int i = 0; i < (int)layout->props.size(); ++i) {
				const Prop &prop = layout->props[i];
				if (prop.kind != PropKind::Tendril && prop.kind != PropKind::WatcherBloom) continue;
				const glm::vec2 at = glm::vec2(chunk) * chunkSize + prop.position;
				if (glm::length(at - eyeXZ) > reach) continue;
				const Key key(layout->coord.x, layout->coord.z, i);
				auto found = living_.find(key);
				if (found == living_.end()) {
					Living fresh;
					fresh.bloom = WatcherBloom(prop.yaw);
					fresh.phase = 6.2831853f * std::fmod(0.618034f * (float)(i + 1) + 0.3f * (float)(layout->coord.x & 7), 1.0f);
					found = living_.emplace(key, fresh).first;
				}
				Living &plant = found->second;
				plant.seen = true;
				const bool inSight = maze.lineOfSight(at, eyeXZ);
				if (prop.kind == PropKind::Tendril) {
					// It sways; but within 2.5 m of an eye it can see, it reaches for it, stopping 35 cm short
					const glm::vec3 root(at.x, ceilingHeight, at.y);
					glm::vec3 want(0.2f * std::sin(0.6f * time + plant.phase), -1.0f, 0.2f * std::cos(0.45f * time + 1.7f * plant.phase));
					const glm::vec3 toEye = eye - root;
					if (inSight && glm::length(glm::vec2(toEye.x, toEye.z)) < 2.5f) {
						const float most = 0.95f * Tendril::bones * Tendril::boneLength;
						want = toEye * std::min(1.0f, std::max(0.0f, glm::length(toEye) - 0.35f) / glm::length(toEye));
						if (glm::length(want) > most) want *= most / glm::length(want);
					}
					plant.target += (want - plant.target) * (1.0f - std::exp(-2.5f * dt));
					plant.tendril.reach(plant.target, 8);
					posed_.push_back(Posed{ PropKind::Tendril, glm::translate(glm::mat4(1.0f), root), plant.tendril.skinning() });
					for (int b = 0; b < Tendril::bones; ++b) {
						bones_.push_back(root + plant.tendril.joint(b));
						bones_.push_back(root + plant.tendril.joint(b + 1));
					}
				} else {
					const glm::vec3 foot(at.x, 0.0f, at.y);
					plant.bloom.update(eye - foot, inSight && glm::length(at - eyeXZ) < 10.0f, time + plant.phase, dt);
					posed_.push_back(Posed{ PropKind::WatcherBloom, glm::translate(glm::mat4(1.0f), foot), plant.bloom.skinning() });
					const glm::vec3 neck = foot + glm::vec3(plant.bloom.skinning()[0] * glm::vec4(0.0f, WatcherBloom::stalkSplit, 0.0f, 1.0f));
					bones_.insert(bones_.end(), { foot, neck, neck, foot + plant.bloom.eye() });
				}
			}
		}
	}
	for (auto it = living_.begin(); it != living_.end();) {
		if (it->second.seen) ++it;
		else it = living_.erase(it);
	}
}
