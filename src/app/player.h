#pragma once

#include <app/camera.h>
#include <world/collision.h>

#include <glm/glm.hpp>
#include <vector>

// The player: walking, running and noclip. It collides with walls as a circle (world/collision.h).

// The player is a circle of this radius, in metres
const float playerRadius = 0.3f;

// How the player moves, in metres and metres per second
const float eyeHeight = 1.6f;
const float walkSpeed = 1.4f;
const float runSpeed = 3.5f;

// The keys that move the player, for one frame
struct PlayerInput {
	float forward = 0.0f;    // +1 forwards, -1 backwards
	float strafe = 0.0f;     // +1 right, -1 left
	bool run = false;
};

struct Player {
	glm::vec3 position = glm::vec3(0.0f, eyeHeight, 0.0f);   // the eye, without the head-bob
	glm::vec3 velocity = glm::vec3(0.0f);
	bool noclip = false;      // fly through walls, floors and ceilings
	float bobPhase = 0.0f;    // head-bob: how far through the stride, in radians (pi per step)
	float bobAmount = 0.0f;   // head-bob strength: 0 standing still, 1 walking, more when running

	// Move for one frame of dt seconds the way the camera faces, sliding along walls,
	// and put the camera at the eye, with the head-bob
	void update(const PlayerInput &input, Camera &camera, float dt, const std::vector<Rect> &walls);
};
