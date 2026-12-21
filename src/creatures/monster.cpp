#include <creatures/monster.h>

#include <world/hash.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>
#include <unordered_set>

namespace {

const float pi = 3.14159265f;
const float thinkEvery = 0.5f;                        // seconds between listening, looking and planning
const float sightRange = 30.0f;                       // metres
const float sightHalfAngle = 75.0f * pi / 180.0f;     // either side of where it faces
const float noticeRange = 3.0f;                       // metres: this close, it notices the player whichever way it faces
const int walkHeard = 4, runHeard = 10;               // cells through which footsteps carry
const float wanderSpeed = 1.0f, investigateSpeed = 1.6f, chaseSpeed = 3.0f;    // metres per second (the player runs at 3.5)
const float strikeRange = 1.2f, caughtRange = 1.8f;   // metres: it strikes from here, and the strike lands within this
const float giveUpChase = 6.0f;                       // seconds unseen before a chase turns into a search
const float searchTime = 14.0f;                       // seconds of searching before it wanders again
const int pathLimit = 2000;                           // cells A* may search

const glm::ivec2 sides[4] = { glm::ivec2(1, 0), glm::ivec2(-1, 0), glm::ivec2(0, 1), glm::ivec2(0, -1) };

uint64_t Key(glm::ivec2 c) {
	return ((uint64_t)(uint32_t)c.x << 32) | (uint32_t)c.y;
}

float WrapAngle(float a) {
	return a - 2.0f * pi * std::floor((a + pi) / (2.0f * pi));
}

}

glm::ivec2 Maze::CellOf(glm::vec2 point) {
	return glm::ivec2(glm::floor(point / cellSize));
}

glm::vec2 Maze::Middle(glm::ivec2 cell) {
	return (glm::vec2(cell) + 0.5f) * cellSize;
}

const ChunkLayout *Maze::layoutOf(glm::ivec2 cell, glm::ivec2 &local) const {
	const glm::ivec2 chunk((int)FloorDiv(cell.x, chunkCells), (int)FloorDiv(cell.y, chunkCells));
	local = cell - chunk * chunkCells;
	return layoutAt_(chunk);
}

bool Maze::wallBetween(glm::ivec2 a, glm::ivec2 b) const {
	glm::ivec2 local;
	if (layoutOf(a, local) == NULL) return true;
	// The edge is the -x (or -z) edge of whichever cell lies further along x (or z)
	const ChunkLayout *layout = layoutOf(glm::max(a, b), local);
	if (layout == NULL) return true;
	return a.x != b.x ? layout->wallX[local.y][local.x] : layout->wallZ[local.y][local.x];
}

bool Maze::walkable(glm::ivec2 cell) const {
	glm::ivec2 local;
	const ChunkLayout *layout = layoutOf(cell, local);
	return layout != NULL && !PoolAt(*layout, local.x, local.y);
}

bool Maze::open(glm::ivec2 a, glm::ivec2 b) const {
	const glm::ivec2 d = b - a;
	return std::abs(d.x) + std::abs(d.y) == 1 && walkable(a) && walkable(b) && !wallBetween(a, b);
}

std::vector<glm::ivec2> Maze::findPath(glm::ivec2 from, glm::ivec2 to, int limit) const {
	std::vector<glm::ivec2> path;
	if (!walkable(from) || !walkable(to)) return path;
	auto estimate = [&](glm::ivec2 c) { return std::abs(c.x - to.x) + std::abs(c.y - to.y); };

	// The cells to look at, by f = steps so far + estimate; of equal f, the one with more steps so far first, which goes
	// straight for the goal instead of widening the search
	struct Entry {
		int f, g;
		glm::ivec2 cell;
		bool operator<(const Entry &o) const { return f != o.f ? f > o.f : g < o.g; }
	};
	struct Visit {
		glm::ivec2 parent;
		int g;
	};
	std::priority_queue<Entry> frontier;
	std::unordered_map<uint64_t, Visit> visits;
	frontier.push(Entry{ estimate(from), 0, from });
	visits[Key(from)] = Visit{ from, 0 };
	int searched = 0;
	while (!frontier.empty()) {
		const Entry current = frontier.top();
		frontier.pop();
		if (current.g > visits[Key(current.cell)].g) continue;    // a shorter way to this cell was found since
		if (current.cell == to) {
			for (glm::ivec2 c = to; c != from; c = visits[Key(c)].parent) path.push_back(c);
			path.push_back(from);
			std::reverse(path.begin(), path.end());
			return path;
		}
		if (++searched > limit) break;
		for (const glm::ivec2 &side : sides) {
			const glm::ivec2 next = current.cell + side;
			if (!open(current.cell, next)) continue;
			auto it = visits.find(Key(next));
			if (it != visits.end() && it->second.g <= current.g + 1) continue;
			visits[Key(next)] = Visit{ current.cell, current.g + 1 };
			frontier.push(Entry{ current.g + 1 + estimate(next), current.g + 1, next });
		}
	}
	return path;
}

bool Maze::lineOfSight(glm::vec2 a, glm::vec2 b) const {
	// Cell by cell along the line, in the order it crosses them (Amanatides and Woo 1987), as the ray tracer walks the
	// grid; every edge it crosses must be open
	glm::ivec2 cell = CellOf(a);
	const glm::ivec2 target = CellOf(b);
	const glm::vec2 d = b - a;
	const glm::ivec2 step(d.x > 0.0f ? 1 : -1, d.y > 0.0f ? 1 : -1);
	const glm::vec2 nextEdge = (glm::vec2(cell) + glm::vec2(d.x > 0.0f ? 1.0f : 0.0f, d.y > 0.0f ? 1.0f : 0.0f)) * cellSize;
	glm::vec2 tNext(d.x != 0.0f ? (nextEdge.x - a.x) / d.x : 2.0f, d.y != 0.0f ? (nextEdge.y - a.y) / d.y : 2.0f);
	const glm::vec2 tGap(d.x != 0.0f ? cellSize / std::fabs(d.x) : 2.0f, d.y != 0.0f ? cellSize / std::fabs(d.y) : 2.0f);
	glm::ivec2 local;
	if (layoutOf(cell, local) == NULL) return false;    // no knowing
	for (int i = 0; i < 256 && cell != target; ++i) {
		glm::ivec2 next = cell;
		if (tNext.x < tNext.y) {
			next.x += step.x;
			tNext.x += tGap.x;
		} else {
			next.y += step.y;
			tNext.y += tGap.y;
		}
		if (wallBetween(cell, next)) return false;
		cell = next;
	}
	return cell == target;
}

void Maze::reach(glm::ivec2 from, int steps, std::vector<std::pair<glm::ivec2, int>> &cells) const {
	cells.clear();
	if (!walkable(from)) return;
	std::unordered_set<uint64_t> seen = { Key(from) };
	cells.push_back(std::make_pair(from, 0));
	for (size_t i = 0; i < cells.size(); ++i) {    // the list is the queue: cells join it in order of their steps
		const glm::ivec2 c = cells[i].first;
		const int s = cells[i].second;
		if (s == steps) continue;
		for (const glm::ivec2 &side : sides) {
			const glm::ivec2 next = c + side;
			if (seen.count(Key(next)) > 0 || !open(c, next)) continue;
			seen.insert(Key(next));
			cells.push_back(std::make_pair(next, s + 1));
		}
	}
}

void Maze::wallsNear(glm::vec2 point, float reach, std::vector<Rect> &walls) const {
	walls.clear();
	const glm::ivec2 lo = glm::ivec2(glm::floor((point - reach) / chunkSize)), hi = glm::ivec2(glm::floor((point + reach) / chunkSize));
	for (int cz = lo.y; cz <= hi.y; ++cz) {
		for (int cx = lo.x; cx <= hi.x; ++cx) {
			const ChunkLayout *layout = layoutAt_(glm::ivec2(cx, cz));
			if (layout == NULL) continue;
			const glm::vec2 offset = glm::vec2((float)cx, (float)cz) * chunkSize;
			for (const Rect &r : ChunkWalls(*layout)) {
				const Rect moved = { r.min + offset, r.max + offset };
				if (glm::length(point - glm::clamp(point, moved.min, moved.max)) <= reach) walls.push_back(moved);
			}
		}
	}
}

Monster::Monster(const SkinnedModel &model) : model_(model), animator_(model) {
	const std::vector<int> feet = { model.joint("Foot.L"), model.joint("Foot.R") };
	if (feet[0] >= 0 && feet[1] >= 0) {
		// It runs with its arms held out in front, as it walks: the model's Run_Arms, not Run, which swings them, so
		// that breaking into a run does not whip the arms round
		if (model.clip("Walk") != NULL) walkStride_ = MeasureStride(model, *model.clip("Walk"), feet);
		if (model.clip("Run_Arms") != NULL) runStride_ = MeasureStride(model, *model.clip("Run_Arms"), feet);

		// How high its feet go in the walk, to tell when one comes down: planted within 15% of the lift above the
		// lowest point, as MeasureStride judges it, and lifted beyond 40%, so that a foot that trembles near either
		// height does not count twice
		const Clip *walk = model.clip("Walk");
		if (walk != NULL) {
			SkeletonPose pose = RestPose(model);
			std::vector<glm::mat4> global;
			float lowest = 1e9f, highest = -1e9f;
			for (int i = 0; i <= 120; ++i) {
				SampleClip(*walk, walk->duration * i / 120.0f, false, pose);
				JointTransforms(model, pose, global);
				for (int foot : feet) {
					lowest = std::min(lowest, global[foot][3].y);
					highest = std::max(highest, global[foot][3].y);
				}
			}
			feet_[0] = feet[0];
			feet_[1] = feet[1];
			plantedBelow_ = lowest + 0.15f * (highest - lowest);
			liftedAbove_ = lowest + 0.4f * (highest - lowest);
		}
	}

	// Its height in the rest pose, to scale it to `height`
	std::vector<glm::mat4> global, skinning;
	JointTransforms(model, RestPose(model), global);
	SkinningMatrices(model, global, skinning);
	float lowest = 1e9f, highest = -1e9f;
	for (const SkinnedVertex &v : model.vertices) {
		glm::vec3 p, n;
		SkinVertex(v, skinning, p, n);
		lowest = std::min(lowest, p.y);
		highest = std::max(highest, p.y);
	}
	if (highest > lowest) scale_ = height / (highest - lowest);
}

const char *Monster::StateName(State state) {
	switch (state) {
	case State::Absent: return "absent";
	case State::Wander: return "wandering";
	case State::Investigate: return "investigating a noise";
	case State::Chase: return "chasing";
	case State::Search: return "searching";
	case State::Strike: return "striking";
	}
	return "?";
}

void Monster::spawn(glm::vec2 position, float yaw, uint64_t seed) {
	state_ = State::Wander;
	position_ = target_ = lastSeen_ = position;
	yaw_ = yaw;
	random_ = seed;
	caught_ = false;
	seesPlayer_ = false;
	path_.clear();
	thinkIn_ = 0.0f;
	waitFor_ = 1.0f;
	stateTime_ = unseenFor_ = 0.0f;
	footDown_[0] = footDown_[1] = true;
	animator_.reset();
	animator_.play(model_.clip("Idle"), NULL, true, 0.0f);
	animator_.matrices(global_, skinning_);
}

void Monster::shift(glm::vec2 by) {
	position_ -= by;
	target_ -= by;
	lastSeen_ -= by;
	const glm::ivec2 cells = glm::ivec2(glm::round(by / cellSize));
	for (glm::ivec2 &c : path_) c -= cells;
}

void Monster::setTarget(const Maze &maze, glm::vec2 target) {
	target_ = target;
	path_ = maze.findPath(Maze::CellOf(position_), Maze::CellOf(target), pathLimit);
	if (!path_.empty()) path_.erase(path_.begin());    // the cell it is in
}

void Monster::wanderTo(const Maze &maze, glm::ivec2 around, int nearest, int farthest) {
	std::vector<std::pair<glm::ivec2, int>> cells;
	maze.reach(around, farthest, cells);
	std::vector<glm::ivec2> choices;
	for (const std::pair<glm::ivec2, int> &c : cells) {
		if (c.second >= nearest) choices.push_back(c.first);
	}
	if (choices.empty()) {
		for (const std::pair<glm::ivec2, int> &c : cells) choices.push_back(c.first);
	}
	if (choices.empty()) return;
	Rng rng(Mix64(random_++));
	setTarget(maze, Maze::Middle(choices[rng.below((int)choices.size())]));
}

void Monster::think(const Maze &maze, glm::vec2 player, Footsteps footsteps) {
	const glm::vec2 toPlayer = player - position_;
	const float distance = glm::length(toPlayer);

	// Sight: near enough, in front of it (or very near), and no wall between it and the player
	const glm::vec2 facing(std::sin(yaw_), std::cos(yaw_));
	const bool inFront = distance < noticeRange || glm::dot(toPlayer / distance, facing) > std::cos(sightHalfAngle);
	seesPlayer_ = distance < sightRange && inFront && maze.lineOfSight(position_, player);

	// Hearing: the cells the player's footsteps carry to, through open edges
	bool hears = false;
	if (footsteps != Footsteps::Silent && distance < (runHeard + 1) * cellSize) {
		std::vector<std::pair<glm::ivec2, int>> cells;
		maze.reach(Maze::CellOf(player), footsteps == Footsteps::Running ? runHeard : walkHeard, cells);
		const glm::ivec2 own = Maze::CellOf(position_);
		hears = std::any_of(cells.begin(), cells.end(), [&](const std::pair<glm::ivec2, int> &c) { return c.first == own; });
	}

	const bool arrived = path_.empty() && glm::length(target_ - position_) < 0.5f;
	auto enter = [&](State state) {
		state_ = state;
		stateTime_ = 0.0f;
		waitFor_ = 0.0f;
	};

	if (seesPlayer_) {
		lastSeen_ = player;
		unseenFor_ = 0.0f;
		if (distance < strikeRange) {
			enter(State::Strike);
			return;
		}
		if (state_ != State::Chase) enter(State::Chase);
		setTarget(maze, player);
	} else if (state_ == State::Chase) {
		// Lost them: on to where they were last seen, then a search round there
		unseenFor_ += thinkEvery;
		if (arrived || unseenFor_ > giveUpChase) {
			enter(State::Search);
			wanderTo(maze, Maze::CellOf(lastSeen_), 1, 3);
		} else {
			setTarget(maze, lastSeen_);
		}
	} else if (hears) {
		lastSeen_ = player;
		if (state_ != State::Investigate) enter(State::Investigate);
		setTarget(maze, player);
	} else if (state_ == State::Investigate && arrived) {
		enter(State::Search);
		waitFor_ = 2.5f;    // it stops, and listens
	} else if (state_ == State::Search && stateTime_ > searchTime) {
		enter(State::Wander);
	} else if ((state_ == State::Wander || state_ == State::Search) && arrived && waitFor_ <= 0.0f) {
		// It stands a while, then goes on somewhere else
		Rng rng(Mix64(random_++));
		waitFor_ = 1.5f + 2.5f * rng.uniform();
		if (state_ == State::Search) wanderTo(maze, Maze::CellOf(lastSeen_), 1, 3);
		else wanderTo(maze, Maze::CellOf(position_), 3, 8);
	}
}

void Monster::move(const Maze &maze, float speed, float dt) {
	// Head for the middle of the next cell of its path, or, in the last cell, for the target itself; when it can see the
	// player, straight at them
	glm::vec2 goal = !path_.empty() ? Maze::Middle(path_.front()) : target_;
	if (state_ == State::Chase && seesPlayer_) goal = lastSeen_;
	else if (!path_.empty() && glm::length(goal - position_) < 0.4f) {
		path_.erase(path_.begin());
		goal = !path_.empty() ? Maze::Middle(path_.front()) : target_;
	}
	const glm::vec2 to = goal - position_;
	if (glm::length(to) < 0.1f) {
		animator_.play(model_.clip("Idle"), NULL, true, 0.3f);
		animator_.advance(dt, 1.0f);
		return;
	}

	// Turn towards it, and slow down to turn: full speed facing it, a shuffle when it is behind
	const float turnRate = state_ == State::Chase ? 4.0f : 2.5f;    // radians per second
	const float wanted = WrapAngle(std::atan2(to.x, to.y) - yaw_);
	yaw_ = WrapAngle(yaw_ + glm::clamp(wanted, -turnRate * dt, turnRate * dt));
	const float facing = std::max(std::cos(wanted), 0.2f);

	// The clip, played at the rate that makes its stride carry the body at the speed wanted
	const bool running = speed > 2.0f && runStride_.length() > 0.0f;
	const Stride &stride = running ? runStride_ : walkStride_;
	animator_.play(model_.clip(running ? "Run_Arms" : "Walk"), &stride, true, 0.35f);    // a fade no joint jumps in (tests/anim_test.cpp)
	const float clipSpeed = stride.duration > 0.0f ? stride.length() / stride.duration * scale_ : 0.0f;    // metres a second at the clip's own rate
	const float rate = clipSpeed > 0.0f ? speed * facing / clipSpeed : 1.0f;
	const float moved = animator_.advance(dt, rate) * scale_;

	std::vector<Rect> walls;
	maze.wallsNear(position_, 1.0f + moved, walls);
	MoveCircle(position_, glm::vec2(std::sin(yaw_), std::cos(yaw_)) * moved, radius, walls);
}

void Monster::update(const Maze &maze, glm::vec2 player, Footsteps footsteps, float dt) {
	if (state_ == State::Absent) return;
	stateTime_ += dt;
	thinkIn_ -= dt;
	if (thinkIn_ <= 0.0f && state_ != State::Strike) {
		think(maze, player, footsteps);
		thinkIn_ = thinkEvery;
	}

	if (state_ == State::Strike) {
		// It faces the player and strikes; the player is caught if still within reach when the blow has landed
		const glm::vec2 to = player - position_;
		yaw_ = std::atan2(to.x, to.y);
		animator_.play(model_.clip("Punch"), NULL, false, 0.15f);
		animator_.advance(dt, 1.0f);
		if (animator_.finished() || animator_.clip() == NULL) {
			if (glm::length(to) < caughtRange) caught_ = true;
			else state_ = State::Chase;
		}
	} else if (waitFor_ > 0.0f) {
		waitFor_ -= dt;
		animator_.play(model_.clip("Idle"), NULL, true, 0.3f);
		animator_.advance(dt, 1.0f);
	} else {
		const float speed = state_ == State::Chase ? chaseSpeed : state_ == State::Investigate ? investigateSpeed : wanderSpeed;
		move(maze, speed, dt);
	}
	animator_.matrices(global_, skinning_);

	// A footfall: a foot that has been lifted comes down
	for (int k = 0; k < 2; ++k) {
		if (feet_[k] < 0) continue;
		const float height = global_[feet_[k]][3].y;
		if (footDown_[k] && height > liftedAbove_) {
			footDown_[k] = false;
		} else if (!footDown_[k] && height < plantedBelow_) {
			footDown_[k] = true;
			++footfalls_;
			lastFootfall_ = glm::vec3(modelMatrix() * global_[feet_[k]][3]);
		}
	}
}

void Monster::bones(std::vector<glm::vec3> &lines) const {
	if (!present()) return;
	const glm::mat4 m = modelMatrix();
	for (size_t i = 0; i < global_.size(); ++i) {
		const int parent = model_.joints[i].parent;
		if (parent < 0) continue;
		lines.push_back(glm::vec3(m * global_[parent][3]));
		lines.push_back(glm::vec3(m * global_[i][3]));
	}
}

glm::mat4 Monster::modelMatrix() const {
	return glm::translate(glm::mat4(1.0f), glm::vec3(position_.x, 0.0f, position_.y))
		* glm::rotate(glm::mat4(1.0f), yaw_, glm::vec3(0.0f, 1.0f, 0.0f)) * glm::scale(glm::mat4(1.0f), glm::vec3(scale_));
}
