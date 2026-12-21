#pragma once

#include <anim/model.h>
#include <anim/pose.h>
#include <world/chunk.h>
#include <world/collision.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

// The maze as the creatures find their way in it, cell by cell, counted from the origin chunk's corner like everything
// else. It reads the layouts of the loaded chunks through `layoutAt`, which gives the layout of a chunk from its place
// counted from the origin chunk, or NULL if that chunk is not loaded (as the ray tracer's scene reads them,
// rt/scene.h). A pool's cells are not walkable, as nobody walks into a pool.
class Maze {
public:
	typedef std::function<const ChunkLayout *(glm::ivec2 chunk)> LayoutAt;

	explicit Maze(LayoutAt layoutAt) : layoutAt_(layoutAt) {}

	const ChunkLayout *layout(glm::ivec2 chunk) const { return layoutAt_(chunk); }    // NULL if it is not loaded

	static glm::ivec2 CellOf(glm::vec2 point);    // the cell a point (metres from the origin) is in
	static glm::vec2 Middle(glm::ivec2 cell);

	bool walkable(glm::ivec2 cell) const;
	// Whether two cells side by side have no wall between them, and both are walkable
	bool open(glm::ivec2 a, glm::ivec2 b) const;
	// The shortest path of cells from one to another, both ends included, searching at most `limit` cells (A*, with
	// the number of steps along x and z as the estimate of what is left). Empty if there is none within the limit.
	std::vector<glm::ivec2> findPath(glm::ivec2 from, glm::ivec2 to, int limit) const;
	// Whether the straight line from a to b (metres, seen from above) crosses no wall and stays in loaded chunks
	bool lineOfSight(glm::vec2 a, glm::vec2 b) const;
	// Every cell that can be walked to from `from` in at most `steps` steps, with its number of steps, nearest first
	// (a breadth-first search through open edges)
	void reach(glm::ivec2 from, int steps, std::vector<std::pair<glm::ivec2, int>> &cells) const;
	// The walls, posts, pillars, pools and props within `reach` metres of a point, for collision, as World::wallsNear
	// gives them round the player, but round any point in the loaded chunks
	void wallsNear(glm::vec2 point, float reach, std::vector<Rect> &walls) const;

private:
	const ChunkLayout *layoutOf(glm::ivec2 cell, glm::ivec2 &local) const;
	bool wallBetween(glm::ivec2 a, glm::ivec2 b) const;    // a wall, or no knowing, as a chunk is not loaded

	LayoutAt layoutAt_;
};

// How much noise the player makes, by how they move
enum class Footsteps { Silent, Walking, Running };

// The Hollow: a tall, dark figure that wanders the maze, hears the player's footsteps, chases what it sees and searches
// where it lost them. If it reaches the player, it strikes, and the player is caught. (The lights near it fail: the
// director says where, src/creatures/director.h.)
//
// Paths are found with A* over the maze's cells; it sees the player if a ray from it to the player crosses no wall
// (a ray cast through the wall map); and it hears footsteps that carry to it through open edges, a few cells for a
// walk and more for a run (a breadth-first search). It moves as its walk and run clips carry it: their strides, measured
// from the feet (anim/pose.h), so that the feet do not slide.
class Monster {
public:
	enum class State { Absent, Wander, Investigate, Chase, Search, Strike };

	explicit Monster(const SkinnedModel &model);

	// Put it on the floor at `position` (metres from the origin), facing `yaw` (radians, 0 along +z), wandering.
	// `seed` makes its choices.
	void spawn(glm::vec2 position, float yaw, uint64_t seed);
	void despawn() { state_ = State::Absent; }
	bool present() const { return state_ != State::Absent; }
	State state() const { return state_; }
	static const char *StateName(State state);

	// One step of dt seconds: it listens, looks, decides and moves. `player` is where the player stands, in metres from
	// the origin.
	void update(const Maze &maze, glm::vec2 player, Footsteps footsteps, float dt);

	// The origin has moved by whole chunks, `by` metres: it moves back by as much, to stay where it is in the maze
	void shift(glm::vec2 by);

	// It has struck the player: the player is caught
	bool caught() const { return caught_; }

	// Its footfalls: how many times a foot has come down on the floor so far, and where the last one landed (metres from
	// the origin), for the sound of its steps
	int footfalls() const { return footfalls_; }
	glm::vec3 lastFootfall() const { return lastFootfall_; }

	glm::vec2 position() const { return position_; }
	float yaw() const { return yaw_; }

	// How it is drawn this frame: from its model's units to metres from the origin, and its pose's skinning matrices
	glm::mat4 modelMatrix() const;
	const std::vector<glm::mat4> &skinning() const { return skinning_; }
	// Its bones, for the skeleton view: for each joint with a parent, the two joints' places (metres from the origin)
	void bones(std::vector<glm::vec3> &lines) const;

	static constexpr float height = 2.1f;      // metres: the model scaled to this
	static constexpr float radius = 0.35f;     // as a circle on the floor, for walls

private:
	void think(const Maze &maze, glm::vec2 player, Footsteps footsteps);
	void wanderTo(const Maze &maze, glm::ivec2 around, int nearest, int farthest);
	void setTarget(const Maze &maze, glm::vec2 target);
	void move(const Maze &maze, float speed, float dt);

	const SkinnedModel &model_;
	Animator animator_;
	Stride walkStride_, runStride_;
	float scale_ = 1.0f;                     // from the model's units to metres

	State state_ = State::Absent;
	glm::vec2 position_ = glm::vec2(0.0f);
	float yaw_ = 0.0f;
	uint64_t random_ = 0;
	bool caught_ = false;

	glm::vec2 target_ = glm::vec2(0.0f);    // where it is going
	std::vector<glm::ivec2> path_;           // cells still to go through, the next first
	float thinkIn_ = 0.0f;                   // seconds until it next listens, looks and plans
	float waitFor_ = 0.0f;                   // seconds it stands still before moving on
	float stateTime_ = 0.0f;                 // seconds in this state
	float unseenFor_ = 0.0f;                 // seconds since it last saw the player, while chasing
	glm::vec2 lastSeen_ = glm::vec2(0.0f);   // where it last saw or heard the player
	bool seesPlayer_ = false;

	// Its feet: their joints; how high a foot is, in the model's space, when it counts as planted and as lifted (15% and
	// 40% of the way up its lift in the walk clip); whether each is down now; and the footfalls so far
	int feet_[2] = { -1, -1 };
	float plantedBelow_ = 0.0f, liftedAbove_ = 0.0f;
	bool footDown_[2] = { true, true };
	int footfalls_ = 0;
	glm::vec3 lastFootfall_ = glm::vec3(0.0f);

	std::vector<glm::mat4> global_, skinning_;    // its pose this frame
};
