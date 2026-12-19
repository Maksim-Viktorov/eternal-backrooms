#pragma once

#include <glm/glm.hpp>
#include <vector>

// The player's collision with walls.
//
// Walls, pillars and doorways all go from the floor to the ceiling, so collision is a 2D problem
// on the floor plan (x, z): the player is a circle, and every wall is a rectangle.

// A wall's footprint on the floor plan: x and z, in metres
struct Rect {
	glm::vec2 min;
	glm::vec2 max;
};

// The player is a circle of this radius, in metres
const float playerRadius = 0.3f;

// Move a circle by `move` without entering any wall.
// A move into a wall becomes a slide along it, because only the part that goes into the wall is taken away.
void MoveCircle(glm::vec2 &centre, glm::vec2 move, float radius, const std::vector<Rect> &walls);
