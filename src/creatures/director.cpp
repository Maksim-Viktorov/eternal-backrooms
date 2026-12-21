#include <creatures/director.h>

#include <world/hash.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace {

const float firstWait = 45.0f;                              // seconds from the start to the first omen
const float shortestWait = 60.0f, longestWait = 120.0f;     // seconds between encounters
const float omenTime = 4.0f;                                // seconds of failing panels before the monster comes
const float eaterRange = 8.0f;                              // metres round the monster that its light-eating reaches
const int nearestSteps = 6, farthestSteps = 12;             // cells from the player, walking, where the monster comes
const float farAway = 45.0f, farTime = 6.0f;                // further than this from the player for this long, it goes
const float longestHunt = 150.0f;                           // seconds, after which a monster that only wanders goes
const float blackTime = 2.0f, fadeTime = 2.5f;              // after the catch: black, then fading back in

}

Director::Director(uint64_t seed) : random_(seed), waitLeft_(firstWait) {}

void Director::quiet(float wait) {
	phase_ = Phase::Quiet;
	waitLeft_ = wait;
	phaseTime_ = 0.0f;
	farFor_ = 0.0f;
	eaterReach_ = 0.0f;
}

void Director::startOver(Monster &monster) {
	monster.despawn();
	Rng rng(Mix64(random_++));
	quiet(shortestWait + (longestWait - shortestWait) * rng.uniform());
}

void Director::spawnNow(Monster &monster, glm::vec2 position, float yaw) {
	monster.spawn(position, yaw, Mix64(random_++));
	phase_ = Phase::Hunt;
	phaseTime_ = 0.0f;
	farFor_ = 0.0f;
	eaterPosition_ = glm::vec3(position.x, 0.0f, position.y);
	eaterReach_ = eaterRange;
}

void Director::shift(glm::vec2 by) {
	spawnAt_ -= by;
	eaterPosition_ -= glm::vec3(by.x, 0.0f, by.y);
}

float Director::brightness() const {
	return phase_ == Phase::Caught ? glm::clamp((phaseTime_ - blackTime) / fadeTime, 0.0f, 1.0f) : 1.0f;
}

bool Director::wakeNow() {
	const bool wake = wake_;
	wake_ = false;
	return wake;
}

void Director::update(const Maze &maze, Monster &monster, glm::vec2 player, glm::vec2 forward, float dt) {
	phaseTime_ += dt;
	switch (phase_) {
	case Phase::Quiet: {
		waitLeft_ -= dt;
		if (waitLeft_ > 0.0f) break;
		// Where it will come: a cell 6 to 12 steps' walk from the player that the player cannot see, ahead of them if
		// there is one
		std::vector<std::pair<glm::ivec2, int>> cells;
		maze.reach(Maze::CellOf(player), farthestSteps, cells);
		std::vector<glm::ivec2> ahead, hidden;
		const glm::vec2 look = glm::length(forward) > 0.0f ? glm::normalize(forward) : glm::vec2(0.0f, -1.0f);
		for (const std::pair<glm::ivec2, int> &c : cells) {
			const glm::vec2 middle = Maze::Middle(c.first);
			if (c.second < nearestSteps || maze.lineOfSight(player, middle)) continue;
			hidden.push_back(c.first);
			if (glm::dot(glm::normalize(middle - player), look) > 0.3f) ahead.push_back(c.first);
		}
		const std::vector<glm::ivec2> &choices = !ahead.empty() ? ahead : hidden;
		if (choices.empty()) {
			waitLeft_ = 1.0f;    // nowhere now (a dead end, or chunks still loading): look again in a second
			break;
		}
		Rng rng(Mix64(random_++));
		spawnAt_ = Maze::Middle(choices[rng.below((int)choices.size())]);
		const glm::vec2 toPlayer = player - spawnAt_;
		spawnYaw_ = std::atan2(toPlayer.x, toPlayer.y);
		phase_ = Phase::Omen;
		phaseTime_ = 0.0f;
		break;
	}
	case Phase::Omen:
		// The panels round where it will come fail, further and further out
		eaterPosition_ = glm::vec3(spawnAt_.x, 0.0f, spawnAt_.y);
		eaterReach_ = eaterRange * std::min(phaseTime_ / omenTime, 1.0f);
		if (phaseTime_ >= omenTime) spawnNow(monster, spawnAt_, spawnYaw_);
		break;
	case Phase::Hunt:
		if (!monster.present()) {
			startOver(monster);
			break;
		}
		eaterPosition_ = glm::vec3(monster.position().x, 0.0f, monster.position().y);
		eaterReach_ = eaterRange;
		if (monster.caught()) {
			monster.despawn();
			phase_ = Phase::Caught;
			phaseTime_ = 0.0f;
			eaterReach_ = 0.0f;
			wake_ = woken_ = false;
			break;
		}
		// It goes once the player has left it far behind, or after a long while of only wandering
		farFor_ = glm::length(monster.position() - player) > farAway ? farFor_ + dt : 0.0f;
		if (farFor_ > farTime || (phaseTime_ > longestHunt && monster.state() == Monster::State::Wander)) startOver(monster);
		break;
	case Phase::Caught:
		// The player wakes halfway through the black, and the picture fades back in
		if (!woken_ && phaseTime_ >= 0.5f * blackTime) wake_ = woken_ = true;
		if (phaseTime_ >= blackTime + fadeTime) {
			Rng rng(Mix64(random_++));
			quiet(shortestWait + (longestWait - shortestWait) * rng.uniform());
		}
		break;
	}
}
