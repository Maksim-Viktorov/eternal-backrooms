#pragma once

#include <glm/glm.hpp>

#include <vector>

// A camera path: a smooth curve through points, a Catmull-Rom spline (Catmull and Rom 1974; the lecture on animation).
// Between two points P1 and P2 it is the cubic that passes through both, leaving P1 heading along P2 - P0 and arriving
// at P2 heading along P3 - P1, so the curve goes through every point and turns smoothly at each. The camera moves
// along it at a steady speed, measured along the curve, and looks a little ahead.
class CameraPath {
public:
	CameraPath() {}
	explicit CameraPath(const std::vector<glm::vec3> &points);    // at least 2 points, else the path is empty

	bool empty() const { return samples_.size() < 2; }
	float length() const { return empty() ? 0.0f : lengths_.back(); }    // metres along the curve

	// The point `distance` metres along the curve, held at its ends
	glm::vec3 at(float distance) const;
	// Which way to look from there: towards the point `ahead` metres further on (along the curve's last stretch at its
	// end), a unit vector
	glm::vec3 lookAt(float distance, float ahead) const;

private:
	std::vector<glm::vec3> samples_;    // the curve, sampled closely
	std::vector<float> lengths_;        // how far along the curve each sample is
};

// A point of the Catmull-Rom segment from p1 (t = 0) to p2 (t = 1), with p0 before it and p3 after it
glm::vec3 CatmullRom(glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3, float t);
