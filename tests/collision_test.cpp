// Tests for the player's collision with walls (src/app/player.cpp).
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <app/player.h>

#include <cmath>
#include <iostream>

static int failures = 0;

// Not assert(), because the Release build turns assert() off
#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			std::cerr << __FILE__ << ":" << __LINE__ << ": failed: " #condition << std::endl; \
			++failures; \
		} \
	} while (0)

// How far a point is from a rectangle: 0 inside it
static float DistanceToRect(glm::vec2 p, const Rect &rect) {
	return glm::length(p - glm::clamp(p, rect.min, rect.max));
}

// Whether a circle overlaps any wall, allowing 0.1 mm for rounding
static bool OverlapsAnyWall(glm::vec2 centre, float radius, const std::vector<Rect> &walls) {
	for (const Rect &wall : walls) {
		if (DistanceToRect(centre, wall) < radius - 1e-4f) return true;
	}
	return false;
}

// A closed room, 10 m x 8 m inside, from (-5, -4) to (5, 4), with 0.2 m thick walls
static std::vector<Rect> Room() {
	return {
		{ { -5.2f, -4.2f }, { -5.0f,  4.2f } },    // west
		{ {  5.0f, -4.2f }, {  5.2f,  4.2f } },    // east
		{ { -5.0f, -4.2f }, {  5.0f, -4.0f } },    // north
		{ { -5.0f,  4.0f }, {  5.0f,  4.2f } },    // south
	};
}

// Running diagonally into a corner: the circle never overlaps a wall, and it ends up
// touching both walls, because it slides along the first wall it meets into the corner
static void TestDiagonalIntoCorner() {
	std::vector<Rect> walls = Room();
	glm::vec2 centre(0.0f, 0.0f);
	glm::vec2 velocity = 3.5f * glm::normalize(glm::vec2(-1.0f, -1.0f));
	bool overlapped = false;
	for (int frame = 0; frame < 600; ++frame) {    // 10 s at 60 frames per second
		MoveCircle(centre, velocity / 60.0f, playerRadius, walls);
		if (OverlapsAnyWall(centre, playerRadius, walls)) overlapped = true;
	}
	CHECK(!overlapped);
	CHECK(std::abs(centre.x - (-5.0f + playerRadius)) < 1e-3f);
	CHECK(std::abs(centre.y - (-4.0f + playerRadius)) < 1e-3f);
}

// Walking into a wall at 30 degrees: the circle stays against the wall and keeps moving along it
static void TestSlideAlongWall() {
	std::vector<Rect> walls = Room();
	glm::vec2 centre(-4.0f, -3.5f);
	glm::vec2 velocity = 1.4f * glm::vec2(std::cos(0.5236f), -std::sin(0.5236f));
	for (int frame = 0; frame < 120; ++frame) {    // 2 s
		MoveCircle(centre, velocity / 60.0f, playerRadius, walls);
	}
	CHECK(std::abs(centre.y - (-4.0f + playerRadius)) < 1e-3f);    // against the north wall
	CHECK(centre.x > -4.0f + 2.3f);                                 // 1.21 m/s along it for 2 s is 2.42 m
}

// One huge move at a thin wall stops at the wall instead of jumping through it
static void TestNoTunnelling() {
	std::vector<Rect> walls = { { { -0.06f, -2.0f }, { 0.06f, 2.0f } } };    // a 12 cm wall
	glm::vec2 centre(-1.0f, 0.0f);
	MoveCircle(centre, glm::vec2(5.0f, 0.0f), playerRadius, walls);           // 5 m in one call
	CHECK(std::abs(centre.x - (-0.06f - playerRadius)) < 1e-3f);
}

// A 1 m doorway lets the 0.6 m wide player through, even aimed off-centre so that it grazes the door frame;
// a 0.5 m gap does not
static void TestDoorways() {
	for (float gap : { 1.0f, 0.5f }) {
		std::vector<Rect> walls = {
			{ { -0.06f, -3.0f }, { 0.06f, -gap / 2.0f } },
			{ { -0.06f, gap / 2.0f }, { 0.06f, 3.0f } },
		};
		glm::vec2 centre(-1.0f, 0.25f);
		bool overlapped = false;
		for (int frame = 0; frame < 120; ++frame) {    // 2 s of walking straight ahead
			MoveCircle(centre, glm::vec2(1.4f / 60.0f, 0.0f), playerRadius, walls);
			if (OverlapsAnyWall(centre, playerRadius, walls)) overlapped = true;
		}
		CHECK(!overlapped);
		if (gap > 2.0f * playerRadius) CHECK(centre.x > 1.0f);    // through the doorway
		else CHECK(centre.x < -0.06f);                            // still in front of the gap
	}
}

// A circle that starts inside a pillar leaves by the nearest side
static void TestPushOutFromInside() {
	std::vector<Rect> walls = { { { -0.3f, -0.3f }, { 0.3f, 0.3f } } };
	glm::vec2 centre(0.1f, 0.0f);    // inside, nearest to the +x side
	MoveCircle(centre, glm::vec2(0.0f), playerRadius, walls);
	CHECK(std::abs(centre.x - (0.3f + playerRadius)) < 1e-3f);
	CHECK(std::abs(centre.y) < 1e-6f);
}

int main() {
	TestDiagonalIntoCorner();
	TestSlideAlongWall();
	TestNoTunnelling();
	TestDoorways();
	TestPushOutFromInside();
	if (failures == 0) std::cout << "All collision tests passed" << std::endl;
	return failures == 0 ? 0 : 1;
}
