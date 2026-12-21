#include <creatures/moths.h>

#include <world/props.h>

#include <algorithm>
#include <cmath>

namespace {

const float pi = 3.14159265f;

// Add a flat polygon (3 or 4 corners, in order round it) with the given normal, turning it to face that way
void AddFace(std::vector<Moths::Vertex> &vertices, std::vector<uint32_t> &indices, std::vector<glm::vec3> corners,
	glm::vec3 normal, Paint paint, float wing) {
	if (glm::dot(glm::cross(corners[1] - corners[0], corners[2] - corners[0]), normal) < 0.0f) std::reverse(corners.begin(), corners.end());
	const uint32_t first = (uint32_t)vertices.size();
	for (const glm::vec3 &c : corners) vertices.push_back(Moths::Vertex{ c, normal, PaintUV(paint), wing });
	for (uint32_t k = 1; k + 1 < corners.size(); ++k) indices.insert(indices.end(), { first, first + k, first + k + 1 });
}

}

void Moths::MakeMesh(std::vector<Vertex> &vertices, std::vector<uint32_t> &indices) {
	vertices.clear();
	indices.clear();
	// The body: a long, thin double pyramid, its eight faces each flat
	const glm::vec3 front(0.0f, 0.0f, 0.016f), back(0.0f, 0.0f, -0.014f);
	const glm::vec3 round[4] = { glm::vec3(0.0045f, 0.0f, 0.0f), glm::vec3(0.0f, 0.004f, 0.0f), glm::vec3(-0.0045f, 0.0f, 0.0f), glm::vec3(0.0f, -0.004f, 0.0f) };
	for (int k = 0; k < 4; ++k) {
		const glm::vec3 a = round[k], b = round[(k + 1) % 4];
		for (const glm::vec3 &tip : { front, back }) {
			const glm::vec3 normal = glm::normalize(glm::cross(b - a, tip - a)) * (tip.z > 0.0f ? 1.0f : -1.0f);
			AddFace(vertices, indices, { a, b, tip }, normal, Wood, 0.0f);
		}
	}
	// The wings, each a plate 0.8 mm thick: a face up and a face down, so that it is seen from both sides
	for (float side : { -1.0f, 1.0f }) {
		for (float up : { -1.0f, 1.0f }) {
			const float y = 0.0004f * up;
			AddFace(vertices, indices, { glm::vec3(0.003f * side, y, 0.009f), glm::vec3(0.035f * side, y, 0.004f),
				glm::vec3(0.031f * side, y, -0.017f), glm::vec3(0.003f * side, y, -0.010f) }, glm::vec3(0.0f, up, 0.0f), Beige, side);
		}
	}
	// Large for a moth, so that it is seen from across a room
	for (Vertex &v : vertices) v.position *= 1.6f;
}

void Moths::update(const Maze &maze, glm::vec3 eye, float dt) {
	// The panels near the eye that have moths: on, and picked by the hash
	struct Panel {
		Key key;
		glm::vec3 point;    // the middle of the ring the swarm circles, 0.25 m under the panel
		float distance;
	};
	std::vector<Panel> panels;
	const glm::vec2 eyeXZ(eye.x, eye.z);
	const glm::ivec2 eyeChunk = glm::ivec2(glm::floor(eyeXZ / chunkSize));
	for (int dz = -1; dz <= 1; ++dz) {
		for (int dx = -1; dx <= 1; ++dx) {
			const glm::ivec2 chunk = eyeChunk + glm::ivec2(dx, dz);
			const ChunkLayout *layout = maze.layout(chunk);
			if (layout == NULL) continue;
			for (int z = 0; z < chunkCells; ++z) {
				for (int x = 0; x < chunkCells; ++x) {
					if (layout->light[z][x] != Light::On) continue;
					const Key key(layout->coord.x * chunkCells + x, layout->coord.z * chunkCells + z);
					if (Hash(seed_, key.first, key.second, Purpose::Moths) % 8 != 0) continue;
					const glm::vec2 at = glm::vec2(chunk) * chunkSize + (glm::vec2(x, z) + glm::vec2(0.5f, 0.375f)) * cellSize;
					const float distance = glm::length(at - eyeXZ);
					if (distance < reach) panels.push_back(Panel{ key, glm::vec3(at.x, ceilingHeight - 0.25f, at.y), distance });
				}
			}
		}
	}
	std::sort(panels.begin(), panels.end(), [](const Panel &a, const Panel &b) { return a.distance < b.distance; });
	if (panels.size() > (size_t)maxSwarms) panels.resize(maxSwarms);

	for (auto &entry : swarms_) entry.second.kept = false;
	instances_.clear();
	for (const Panel &panel : panels) {
		auto found = swarms_.find(panel.key);
		if (found == swarms_.end()) {
			// A new swarm, about the light already
			Swarm swarm;
			swarm.random = Rng(Hash(seed_, panel.key.first, panel.key.second, Purpose::Moths) ^ 0x5bd1e995ULL);
			swarm.turn = swarm.random.chance(0.5f) ? 1.0f : -1.0f;
			for (Moth &m : swarm.moths) {
				const float angle = 2.0f * pi * swarm.random.uniform();
				m.position = glm::vec3(0.35f * std::cos(angle), 0.2f * swarm.random.uniform() - 0.1f, 0.35f * std::sin(angle));
				m.velocity = 0.8f * glm::vec3(-std::sin(angle), 0.0f, std::cos(angle)) * swarm.turn;
				m.flap = 2.0f * pi * swarm.random.uniform();
			}
			found = swarms_.emplace(panel.key, swarm).first;
		}
		Swarm &swarm = found->second;
		swarm.kept = true;
		move(swarm, dt);
		for (const Moth &m : swarm.moths) {
			glm::vec3 heading = glm::length(m.velocity) > 1e-4f ? glm::normalize(m.velocity) : glm::vec3(0.0f, 0.0f, 1.0f);
			heading.y = glm::clamp(heading.y, -0.6f, 0.6f);    // never straight up or down, where its frame is undefined
			instances_.push_back(Instance{ glm::vec4(panel.point + m.position, 0.15f + 0.55f * std::sin(m.flap)),
				glm::vec4(glm::normalize(heading), 0.0f) });
		}
	}
	for (auto it = swarms_.begin(); it != swarms_.end();) {
		if (it->second.kept) ++it;
		else it = swarms_.erase(it);
	}
}

void Moths::move(Swarm &swarm, float dt) {
	// In steps of at most 1/60 s, so that the springs stay steady whatever the frame time
	const int steps = std::max(1, (int)std::ceil(dt * 60.0f));
	const float h = dt / steps;
	for (int step = 0; step < steps; ++step) {
		glm::vec3 accelerations[perSwarm];
		for (int i = 0; i < perSwarm; ++i) {
			const Moth &m = swarm.moths[i];
			glm::vec3 separation(0.0f), alignment(0.0f), cohesion(0.0f);
			int near = 0;
			for (int j = 0; j < perSwarm; ++j) {
				if (j == i) continue;
				const glm::vec3 d = swarm.moths[j].position - m.position;
				const float l = glm::length(d);
				if (l < 0.5f) {
					alignment += swarm.moths[j].velocity;
					cohesion += swarm.moths[j].position;
					++near;
				}
				if (l < 0.15f) separation -= d / std::max(l * l, 0.03f * l);    // no harder than at 3 cm
			}
			glm::vec3 a = 0.12f * separation;
			if (near > 0) {
				a += 1.2f * (alignment / (float)near - m.velocity);
				a += 0.8f * (cohesion / (float)near - m.position);
			}
			// The light: drawn to a ring 0.35 m round the point under the panel, and round it, all one way
			const float r = glm::length(m.position);
			if (r > 1e-4f) a -= 10.0f * (r - 0.35f) * m.position / r;
			const glm::vec3 round = glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), m.position);
			if (glm::length(round) > 1e-4f) a += 1.5f * swarm.turn * glm::normalize(round);
			// Not far below the light (and see below for the ceiling)
			if (m.position.y < -0.4f) a.y += 10.0f * (-0.4f - m.position.y);
			// Its own jitter
			a += 10.0f * glm::vec3(swarm.random.uniform() - 0.5f, 0.6f * (swarm.random.uniform() - 0.5f), swarm.random.uniform() - 0.5f);
			accelerations[i] = a;
		}
		for (int i = 0; i < perSwarm; ++i) {
			Moth &m = swarm.moths[i];
			m.velocity += accelerations[i] * h;
			const float speed = glm::length(m.velocity);
			if (speed > maxSpeed) m.velocity *= maxSpeed / speed;
			else if (speed < minSpeed && speed > 1e-6f) m.velocity *= minSpeed / speed;
			m.position += m.velocity * h;
			// It bumps against the panel, 5 cm under the ceiling, and drops away from it
			if (m.position.y > 0.2f) {
				m.position.y = 0.2f;
				m.velocity.y = -std::fabs(m.velocity.y);
			}
			m.flap += 2.0f * pi * 12.0f * h;    // 12 wingbeats a second
		}
	}
}
