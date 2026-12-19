#include <world/collision.h>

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
