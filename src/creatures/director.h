#pragma once

#include <creatures/monster.h>

#include <glm/glm.hpp>

#include <cstdint>

// The encounter director keeps the endless maze from feeling empty. A while after the start, and a minute or two after
// each encounter, it sends the Hollow: first an omen, the panels a few rooms away failing one by one as something comes
// nearer, then the monster itself, out of the player's sight. It takes the monster away again once the player has left
// it far behind or it has lost interest, and when the monster catches the player the picture cuts to black and the
// player wakes somewhere else in the maze.
class Director {
public:
	enum class Phase { Quiet, Omen, Hunt, Caught };

	explicit Director(uint64_t seed);

	// One step of dt seconds. `player` is where the player stands, in metres from the origin, and `forward` the way they
	// look, seen from above.
	void update(const Maze &maze, Monster &monster, glm::vec2 player, glm::vec2 forward, float dt);

	// The monster now, at `position`, facing `yaw` (for a viewpoint that shows it)
	void spawnNow(Monster &monster, glm::vec2 position, float yaw);

	// The player is somewhere else now (a teleport, a new maze): the monster goes, and the next one comes later
	void startOver(Monster &monster);

	// Send the monster now (key H), instead of when the wait is over: its omen starts at the next update. Nothing
	// changes if it is on its way or here already.
	void callNow() {
		if (phase_ == Phase::Quiet) waitLeft_ = 0.0f;
	}

	// The origin has moved by whole chunks, `by` metres
	void shift(glm::vec2 by);

	// Where the panels fail, and out to how many metres (0 for nowhere): around the omen, then around the monster
	glm::vec3 eaterPosition() const { return eaterPosition_; }
	float eaterReach() const { return eaterReach_; }

	// How bright the picture is: 1, but 0 once the player is caught, fading back in as they wake
	float brightness() const;

	// True once, while the picture is black after the player is caught: move the player now
	bool wakeNow();

	Phase phase() const { return phase_; }
	float timeToNext() const { return phase_ == Phase::Quiet ? waitLeft_ : 0.0f; }    // seconds until the next omen

private:
	void quiet(float wait);

	uint64_t random_;
	Phase phase_ = Phase::Quiet;
	float waitLeft_;               // in Quiet: seconds until the omen
	float phaseTime_ = 0.0f;       // seconds in this phase
	float farFor_ = 0.0f;          // seconds the monster has been far from the player
	glm::vec2 spawnAt_ = glm::vec2(0.0f);
	float spawnYaw_ = 0.0f;
	glm::vec3 eaterPosition_ = glm::vec3(0.0f);
	float eaterReach_ = 0.0f;
	bool wake_ = false, woken_ = false;
};
