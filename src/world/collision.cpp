#include <world/collision.h>

#include <cmath>

// How far a circle reaches into a rectangle: 0 if they do not overlap
static float Depth(glm::vec2 centre, float radius, const Rect &rect) {
	glm::vec2 away = centre - glm::clamp(centre, rect.min, rect.max);
	float distance2 = glm::dot(away, away);
	if (distance2 >= radius * radius) return 0.0f;
	if (distance2 > 0.0f) return radius - std::sqrt(distance2);
	// The centre is inside: the circle is in by its radius plus the way to the nearest side
	float nearest = glm::min(glm::min(centre.x - rect.min.x, rect.max.x - centre.x), glm::min(centre.y - rect.min.y, rect.max.y - centre.y));
	return radius + nearest;
}

// Push a circle out of one rectangle that it overlaps
static void PushOut(glm::vec2 &centre, float radius, const Rect &rect) {
	// The point of the rectangle closest to the centre
	glm::vec2 closest = glm::clamp(centre, rect.min, rect.max);
	glm::vec2 away = centre - closest;
	float distance2 = glm::dot(away, away);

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
}

void MoveCircle(glm::vec2 &centre, glm::vec2 move, float radius, const std::vector<Rect> &walls) {
	// Move in steps of at most 5 cm, so that even a very fast move cannot jump over a 12 cm wall.
	// There is always at least one step, so a circle that starts inside a wall is pushed out too.
	const float maxStep = 0.05f;
	int steps = glm::max(1, (int)std::ceil(glm::length(move) / maxStep));
	for (int s = 0; s < steps; ++s) {
		centre += move / (float)steps;

		// Push out of the wall the circle is deepest in, then look again, until it is free (in a corner,
		// pushing out of one wall can leave it in the other). Deepest first matters where two walls meet in
		// a flat line: the circle presses on the side of one and only touches the corner of the other,
		// and a push away from that corner would nudge it along the wall.
		for (int round = 0; round < 8; ++round) {
			const Rect *deepest = NULL;
			float most = 0.0f;
			for (const Rect &wall : walls) {
				float depth = Depth(centre, radius, wall);
				if (depth > most) {
					most = depth;
					deepest = &wall;
				}
			}
			if (deepest == NULL) break;
			PushOut(centre, radius, *deepest);
		}
	}
}
