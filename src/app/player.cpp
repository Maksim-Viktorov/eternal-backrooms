#include <app/player.h>

#include <glm/gtc/constants.hpp>
#include <cmath>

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
