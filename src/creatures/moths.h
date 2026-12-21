#pragma once

#include <creatures/monster.h>
#include <world/hash.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <utility>
#include <vector>

// Moths, in swarms round some of the lit ceiling panels near the player: boids (Reynolds 1987). Each moth steers by
// the moths near it, keeping clear of the nearest (separation), flying the way they fly (alignment) and keeping with
// them (cohesion); by the light, round which it circles; and by a jitter of its own, which makes the flight erratic.
// They are drawn all at once, one small mesh many times over (instancing: shaders/instanced.vert), and are too small
// to matter to the ray tracer, which leaves them out.
class Moths {
public:
	static const int perSwarm = 14;
	static const int maxSwarms = 8;
	static constexpr float reach = 14.0f;    // metres from the player within which panels have moths
	static constexpr float minSpeed = 0.25f, maxSpeed = 1.0f;    // metres a second

	// What shaders/instanced.vert takes for each moth
	struct Instance {
		glm::vec4 place;      // where it is, measured from the floating origin; w: how far its wings are raised, radians
		glm::vec4 heading;    // xyz: which way it flies, of unit length
	};
	// A vertex of the moth's mesh, which flies along +z with its back up (+y) and its wings along x, in the palette's
	// colours (world/props.h), to be drawn in the Painted material
	struct Vertex {
		glm::vec3 position;
		glm::vec3 normal;
		glm::vec2 uv;
		float wing;    // -1 or 1 on a wing, by its side; 0 on the body
	};
	// The mesh: a body 5 cm long and two wings 11 cm across, each a thin plate with a face up and a face down
	static void MakeMesh(std::vector<Vertex> &vertices, std::vector<uint32_t> &indices);

	explicit Moths(uint64_t seed) : seed_(seed) {}

	// Give swarms to the nearest panels within reach of the eye (measured from the origin) that are on and that the
	// seed's hash picks, one in eight; move every moth on by dt; forget the swarms of panels no longer chosen
	void update(const Maze &maze, glm::vec3 eye, float dt);
	const std::vector<Instance> &instances() const { return instances_; }

private:
	struct Moth {
		glm::vec3 position;    // from the point its swarm circles, just under the panel
		glm::vec3 velocity;
		float flap;            // the wings' phase, radians
	};
	struct Swarm {
		Moth moths[perSwarm];
		Rng random = Rng(0);
		float turn = 1.0f;     // which way round the light it circles: 1 or -1
		bool kept = false;     // this frame
	};
	typedef std::pair<int64_t, int64_t> Key;    // the panel's cell, counted from chunk (0, 0)'s corner
	void move(Swarm &swarm, float dt);

	uint64_t seed_;
	std::map<Key, Swarm> swarms_;
	std::vector<Instance> instances_;
};
