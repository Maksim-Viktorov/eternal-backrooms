#include <app/camera_path.h>

#include <algorithm>

glm::vec3 CatmullRom(glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3, float t) {
	const float t2 = t * t, t3 = t2 * t;
	return 0.5f * (2.0f * p1 + (p2 - p0) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 + (3.0f * p1 - p0 - 3.0f * p2 + p3) * t3);
}

CameraPath::CameraPath(const std::vector<glm::vec3> &points) {
	if (points.size() < 2) return;
	// The first and last segments need a point beyond each end: the next point reflected through the end, so that the
	// curve leaves the first point and reaches the last heading straight along its segment
	std::vector<glm::vec3> p;
	p.push_back(2.0f * points[0] - points[1]);
	p.insert(p.end(), points.begin(), points.end());
	p.push_back(2.0f * points.back() - points[points.size() - 2]);

	const int perSegment = 16;
	samples_.push_back(points[0]);
	lengths_.push_back(0.0f);
	for (size_t i = 1; i + 2 < p.size(); ++i) {
		for (int s = 1; s <= perSegment; ++s) {
			const glm::vec3 q = CatmullRom(p[i - 1], p[i], p[i + 1], p[i + 2], (float)s / perSegment);
			lengths_.push_back(lengths_.back() + glm::length(q - samples_.back()));
			samples_.push_back(q);
		}
	}
}

glm::vec3 CameraPath::at(float distance) const {
	if (samples_.empty()) return glm::vec3(0.0f);
	if (distance <= 0.0f) return samples_.front();
	if (distance >= lengths_.back()) return samples_.back();
	// The two samples either side, and the point between them
	const size_t i = std::upper_bound(lengths_.begin(), lengths_.end(), distance) - lengths_.begin();
	const float span = lengths_[i] - lengths_[i - 1];
	return glm::mix(samples_[i - 1], samples_[i], span > 0.0f ? (distance - lengths_[i - 1]) / span : 0.0f);
}

glm::vec3 CameraPath::lookAt(float distance, float ahead) const {
	if (empty()) return glm::vec3(0.0f, 0.0f, -1.0f);
	glm::vec3 to = at(distance + ahead) - at(distance);
	if (glm::length(to) < 1e-3f) to = samples_.back() - samples_[samples_.size() - 2];
	return glm::normalize(to);
}
