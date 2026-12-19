#pragma once

#include <glm/glm.hpp>

// A first-person camera: an eye position, and a viewing direction given by two angles,
// the rotational degrees of freedom from the lecture on transformations.
//   yaw    turns around the vertical axis: 0 looks along -z, and a positive yaw turns right
//   pitch  looks up (positive) or down, and stays within 89 degrees so that the view never flips over
struct Camera {
	glm::vec3 position = glm::vec3(0.0f);   // the eye, in metres
	float yaw = 0.0f;                       // radians
	float pitch = 0.0f;                     // radians
	float fovDegrees = 70.0f;               // vertical field of view
	float zNear = 0.05f;                    // metres: the player's 0.3 m radius keeps walls farther away than this
	float zFar = 200.0f;

	// Turn by these angles, in radians
	void turn(float yawChange, float pitchChange);

	// Unit vectors: where the camera looks, and its right-hand side (always level)
	glm::vec3 forward() const;
	glm::vec3 right() const;

	glm::mat4 viewMatrix() const;
	glm::mat4 projectionMatrix(float aspect) const;
};
