// Tests for the player's movement and its collision with walls (src/app/player.cpp).
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <app/camera_path.h>
#include <app/player.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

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

// A flat wall made of two rectangles that touch, as where a wall crosses a chunk border: running along it,
// pressed into it at 45 degrees, moves the circle exactly as far as along one long wall, with no nudge at the seam.
// (The corner of the other rectangle must not push the circle along the wall.)
static void TestSlideOverSeam() {
	Rect a = { { -5.0f, -1.0f }, { 0.0f, 0.0f } }, b = { { 0.0f, -1.0f }, { 5.0f, 0.0f } };
	for (int order = 0; order < 2; ++order) {
		std::vector<Rect> walls = order == 0 ? std::vector<Rect>{ a, b } : std::vector<Rect>{ b, a };
		for (float dir : { 1.0f, -1.0f }) {
			glm::vec2 centre(-dir, playerRadius);
			glm::vec2 velocity(dir * 2.47f, -2.47f);    // 3.5 m/s, half of it into the wall
			for (int frame = 0; frame < 60; ++frame) MoveCircle(centre, velocity / 60.0f, playerRadius, walls);
			CHECK(std::abs(centre.x - (-dir + dir * 2.47f)) < 1e-4f);    // 2.47 m along the wall in 1 s
			CHECK(std::abs(centre.y - playerRadius) < 1e-4f);            // touching it
		}
	}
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

// The plan's check for M1: the player runs diagonally into a corner of the room, with the keys and camera
// as the program uses them, and is never inside a wall; it ends up in the corner, with the camera at eye height
static void TestPlayerRunsIntoCorner() {
	std::vector<Rect> walls = Room();
	Player player;
	Camera camera;
	camera.yaw = glm::radians(-45.0f);    // facing (-x, -z): the north-west corner
	PlayerInput input;
	input.forward = 1.0f;
	input.run = true;
	bool overlapped = false;
	for (int frame = 0; frame < 600; ++frame) {    // 10 s at 60 frames per second
		player.update(input, camera, 1.0f / 60.0f, walls);
		if (OverlapsAnyWall(glm::vec2(player.position.x, player.position.z), playerRadius, walls)) overlapped = true;
	}
	CHECK(!overlapped);
	CHECK(std::abs(player.position.x - (-5.0f + playerRadius)) < 1e-3f);
	CHECK(std::abs(player.position.z - (-4.0f + playerRadius)) < 1e-3f);
	CHECK(std::abs(camera.position.y - eyeHeight) < 0.01f);    // stopped in the corner, so the head-bob has died away
}

// Walking and running settle at 1.4 and 3.5 m/s, and walking diagonally (forward and sideways keys together) is not faster
static void TestSpeeds() {
	std::vector<Rect> noWalls;
	for (bool run : { false, true }) {
		for (float strafe : { 0.0f, 1.0f }) {
			Player player;
			Camera camera;
			PlayerInput input;
			input.forward = 1.0f;
			input.strafe = strafe;
			input.run = run;
			for (int frame = 0; frame < 120; ++frame) player.update(input, camera, 1.0f / 60.0f, noWalls);
			glm::vec3 before = player.position;
			player.update(input, camera, 1.0f / 60.0f, noWalls);
			float speed = glm::length(player.position - before) * 60.0f;
			CHECK(std::abs(speed - (run ? runSpeed : walkSpeed)) < 0.01f);
		}
	}
}

// Noclip flies through a wall and upwards where the camera looks;
// walking again puts the player back on the floor, on the side of the wall it reached
static void TestNoclip() {
	std::vector<Rect> walls = { { { -0.06f, -3.0f }, { 0.06f, 3.0f } } };
	Player player;
	player.position = glm::vec3(-1.0f, eyeHeight, 0.0f);
	Camera camera;
	camera.yaw = glm::radians(90.0f);      // facing +x, towards the wall
	camera.pitch = glm::radians(20.0f);    // and a little upwards
	PlayerInput input;
	input.forward = 1.0f;
	player.noclip = true;
	for (int frame = 0; frame < 120; ++frame) player.update(input, camera, 1.0f / 60.0f, walls);
	CHECK(player.position.x > 1.0f);
	CHECK(player.position.y > eyeHeight + 0.5f);

	player.noclip = false;
	player.update(PlayerInput(), camera, 1.0f / 60.0f, walls);
	CHECK(std::abs(player.position.y - eyeHeight) < 1e-6f);
	CHECK(player.position.x > 0.06f + playerRadius - 1e-3f);
}

// The camera path's spline: it passes through every point it is given; along a straight line it is that line, with its
// length; a step of 10 cm along it moves 10 cm; and round a corner of a corridor it stays within 0.25 m of the corridor's
// middle line, so the camera keeps clear of the walls
static float DistanceToSegment(glm::vec3 p, glm::vec3 a, glm::vec3 b) {
	const float t = glm::clamp(glm::dot(p - a, b - a) / glm::dot(b - a, b - a), 0.0f, 1.0f);
	return glm::length(p - (a + t * (b - a)));
}

static void TestCameraPath() {
	const std::vector<glm::vec3> points = { glm::vec3(0.0f), glm::vec3(2.5f, 0.0f, 0.0f), glm::vec3(5.0f, 0.0f, 0.0f), glm::vec3(5.0f, 0.0f, 2.5f), glm::vec3(5.0f, 0.0f, 5.0f) };
	for (size_t i = 1; i + 2 < points.size(); ++i) {
		CHECK(glm::length(CatmullRom(points[i - 1], points[i], points[i + 1], points[i + 2], 0.0f) - points[i]) < 1e-5f);
		CHECK(glm::length(CatmullRom(points[i - 1], points[i], points[i + 1], points[i + 2], 1.0f) - points[i + 1]) < 1e-5f);
	}
	const CameraPath straight({ glm::vec3(0.0f), glm::vec3(2.0f, 0.0f, 0.0f), glm::vec3(4.0f, 0.0f, 0.0f) });
	CHECK(std::abs(straight.length() - 4.0f) < 1e-4f);
	CHECK(glm::length(straight.at(1.3f) - glm::vec3(1.3f, 0.0f, 0.0f)) < 1e-4f);
	const CameraPath corner(points);
	float worstStep = 0.0f, farthest = 0.0f;
	for (float d = 0.0f; d + 0.1f <= corner.length(); d += 0.1f) {
		worstStep = std::max(worstStep, std::abs(glm::length(corner.at(d + 0.1f) - corner.at(d)) - 0.1f));
		const glm::vec3 p = corner.at(d);
		farthest = std::max(farthest, std::min(DistanceToSegment(p, points[0], points[2]), DistanceToSegment(p, points[2], points[4])));
	}
	CHECK(worstStep < 0.002f);
	CHECK(farthest < 0.25f);
	CHECK(glm::length(corner.lookAt(corner.length(), 2.5f) - glm::vec3(0.0f, 0.0f, 1.0f)) < 1e-3f);
	std::cout << "Camera path: " << corner.length() << " m round a corner of two 5 m corridors, within " << farthest
	          << " m of their middle lines; steps of 10 cm right within " << worstStep * 1000.0f << " mm" << std::endl;
}

int main() {
	TestCameraPath();
	TestDiagonalIntoCorner();
	TestSlideAlongWall();
	TestSlideOverSeam();
	TestNoTunnelling();
	TestDoorways();
	TestPushOutFromInside();
	TestPlayerRunsIntoCorner();
	TestSpeeds();
	TestNoclip();
	if (failures == 0) std::cout << "All player and collision tests passed" << std::endl;
	return failures == 0 ? 0 : 1;
}
