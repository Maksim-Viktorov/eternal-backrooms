#include <app/camera.h>

#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

void Camera::turn(float yawChange, float pitchChange) {
	yaw += yawChange;
	const float maxPitch = glm::radians(89.0f);
	pitch = glm::clamp(pitch + pitchChange, -maxPitch, maxPitch);
}

glm::vec3 Camera::forward() const {
	// Start looking along -z, tilt up by the pitch, then turn right by the yaw
	return glm::vec3(std::cos(pitch) * std::sin(yaw), std::sin(pitch), -std::cos(pitch) * std::cos(yaw));
}

glm::vec3 Camera::right() const {
	// Level and at a right angle to forward(): forward() x up, without the pitch
	return glm::vec3(std::cos(yaw), 0.0f, std::sin(yaw));
}

glm::mat4 Camera::viewMatrix() const {
	// As in the lecture on viewing: the eye, a point it looks at, and which way is up
	return glm::lookAt(position, position + forward(), glm::vec3(0.0f, 1.0f, 0.0f));
}

glm::mat4 Camera::projectionMatrix(float aspect) const {
	return glm::perspective(glm::radians(fovDegrees), aspect, zNear, zFar);
}
