#include <app/player.h>

#include <glm/gtc/constants.hpp>
#include <cmath>

// Push a circle out of one rectangle, if they overlap. Returns whether the circle had to move.
static bool PushOut(glm::vec2 &centre, float radius, const Rect &rect) {
	// The point of the rectangle closest to the centre
	glm::vec2 closest = glm::clamp(centre, rect.min, rect.max);
	glm::vec2 away = centre - closest;
	float distance2 = glm::dot(away, away);
	if (distance2 >= radius * radius) return false;

	if (distance2 > 0.0f) {
		// The centre is outside the rectangle but nearer than the radius: move straight away from the closest point.
		// Against a flat side this push is along the side's normal, so the move along the side is kept: that is the slide.
		float distance = std::sqrt(distance2);
		centre += away * ((radius - distance) / distance);
	} else {
		// The centre is inside the rectangle (after noclip, say): leave by the nearest side
		float toLeft = centre.x - rect.min.x, toRight = rect.max.x - centre.x;
		float toBack = centre.y - rect.min.y, toFront = rect.max.y - centre.y;
		float nearest = glm::min(glm::min(toLeft, toRight), glm::min(toBack, toFront));
		if (nearest == toLeft) centre.x = rect.min.x - radius;
		else if (nearest == toRight) centre.x = rect.max.x + radius;
		else if (nearest == toBack) centre.y = rect.min.y - radius;
		else centre.y = rect.max.y + radius;
	}
	return true;
}

void MoveCircle(glm::vec2 &centre, glm::vec2 move, float radius, const std::vector<Rect> &walls) {
	// Move in steps of at most 5 cm, so that even a very fast move cannot jump over a 12 cm wall.
	// There is always at least one step, so a circle that starts inside a wall is pushed out too.
	const float maxStep = 0.05f;
	int steps = glm::max(1, (int)std::ceil(glm::length(move) / maxStep));
	for (int s = 0; s < steps; ++s) {
		centre += move / (float)steps;

		// In a corner, pushing out of one wall can push into the other, so repeat until nothing moves
		for (int round = 0; round < 4; ++round) {
			bool pushed = false;
			for (const Rect &wall : walls) {
				if (PushOut(centre, radius, wall)) pushed = true;
			}
			if (!pushed) break;
		}
	}
}

void Player::update(const PlayerInput &input, Camera &camera, float dt, const std::vector<Rect> &walls) {
	// Which way the keys push: along the floor when walking, or exactly where the camera looks in noclip
	glm::vec3 forward = camera.forward();
	if (!noclip) forward = glm::normalize(glm::vec3(forward.x, 0.0f, forward.z));
	glm::vec3 wish = input.forward * forward + input.strafe * camera.right();
	if (glm::length(wish) > 1.0f) wish = glm::normalize(wish);    // so that a diagonal is not faster
	float speed = input.run ? runSpeed : walkSpeed;
	if (noclip) speed *= 2.0f;

	// Smoothed acceleration: the velocity closes about two thirds of the gap to the wished velocity every 0.1 s.
	// This exponential approach behaves the same at any frame rate.
	float blend = 1.0f - std::exp(-dt / 0.1f);
	velocity += (wish * speed - velocity) * blend;

	float walked = 0.0f;    // how far the player really got this frame, for the head-bob
	if (noclip) {
		position += velocity * dt;
	} else {
		glm::vec2 centre(position.x, position.z), before = centre;
		MoveCircle(centre, glm::vec2(velocity.x, velocity.z) * dt, playerRadius, walls);
		walked = glm::length(centre - before);
		position = glm::vec3(centre.x, eyeHeight, centre.y);    // also back on the floor after noclip
	}

	// Head-bob, from the distance really walked, so that walking into a wall does not bob:
	// the eye dips once per step and sways sideways once per stride of two steps.
	// Running takes longer steps and bobs more.
	float speedNow = dt > 0.0f ? walked / dt : 0.0f;
	float running = glm::clamp((speedNow - walkSpeed) / (runSpeed - walkSpeed), 0.0f, 1.0f);
	float stepLength = glm::mix(0.75f, 1.25f, running);
	bobPhase += glm::pi<float>() * walked / stepLength;
	float wishedAmount = glm::min(speedNow / walkSpeed, 1.0f) + 0.6f * running;
	bobAmount += (wishedAmount - bobAmount) * blend;
	float up = 0.035f * bobAmount * std::sin(2.0f * bobPhase);
	float side = 0.02f * bobAmount * std::sin(bobPhase);

	camera.position = position + glm::vec3(0.0f, up, 0.0f) + side * camera.right();
}
