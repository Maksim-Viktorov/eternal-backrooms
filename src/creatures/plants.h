#pragma once

#include <anim/model.h>
#include <creatures/monster.h>
#include <world/chunk.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <map>
#include <tuple>
#include <vector>

// The living plants, which the generator places as props (PropKind::Tendril and PropKind::WatcherBloom, in
// world/chunk.cpp) and this brings to life: tendrils that hang from the ceiling and reach for the player, and watcher
// blooms that turn their glowing eye to follow them. Each is a skinned mesh made in code, posed every frame.

// A skinned mesh made in code
struct PlantMesh {
	std::vector<SkinnedVertex> vertices;
	std::vector<uint32_t> indices;    // three per triangle, counter-clockwise seen from outside
};

// A tendril: a chain of bones hanging from the ceiling, bent by cyclic coordinate descent (CCD; Wang and Chen 1991).
// Working from the bone at the tip back to the one at the root, each bone in turn is swung about its joint so that
// the tip points at the target, carrying the bones below it along; a few sweeps bring the tip there, or as near as
// it can go. No bone may bend more than maxBend from the one above it (the first from straight down), so the chain
// curls smoothly rather than folding. Each bone's frame comes from the one above it by the smallest turn between
// them (parallel transport), so the tube never twists, and the rings of its mesh near a joint follow both bones,
// half and half at the joint, so it bends without collapsing: linear blend skinning shrinks a ring at a bend of
// angle a to cos(a / 2) of its width, which maxBend keeps above 97%.
class Tendril {
public:
	static const int bones = 10;
	static constexpr float boneLength = 0.12f;    // metres: 1.2 m in all
	static constexpr float maxBend = 0.42f;       // radians, 24 degrees

	Tendril();    // hanging straight down

	// Bend the chain so that its tip goes as near `target` (metres from the root) as it can: `sweeps` sweeps of CCD
	void reach(glm::vec3 target, int sweeps);

	glm::vec3 joint(int i) const;        // where joint i is, from the root; joint `bones` is the tip
	glm::vec3 direction(int i) const;    // which way bone i points, from joint i to joint i + 1
	// The skinning matrices of the bones: for a vertex of the mesh below, from the root hanging straight down to
	// where the bones have taken it
	std::vector<glm::mat4> skinning() const;

	// The tendril's mesh: a tube that tapers from 9 cm across at the root, at (0, 0, 0), to a point 1.2 m below,
	// with rings of 8 corners every quarter of a bone
	static PlantMesh MakeMesh();
	static const int ringsPerBone = 4, sides = 8;

private:
	glm::vec3 directions_[bones];
};

// A watcher bloom: a stalk 1.1 m tall, and at its top a violet flower with an eye in it. Two bones, which look at the
// player between them (a two-bone look-at): the lower half of the stalk turns about the vertical to face them and
// leans a little their way; the upper half with the flower tilts, nodding the eye down at them or raising it up. Both
// turn at a limited rate, so that the bloom is seen to turn.
class WatcherBloom {
public:
	static constexpr float stalkSplit = 0.6f;     // metres up: where the upper bone begins
	static constexpr float headHeight = 1.1f;     // the middle of the flower, in the bind pose
	static constexpr float turnRate = 1.6f;       // radians a second, at most, about either axis

	explicit WatcherBloom(float yaw);    // facing (sin yaw, cos yaw), its head hanging

	// Turn towards looking at `target` (metres from its foot); or, with `awake` false, let the head droop and the
	// bloom drift, `time` seconds into its life
	void update(glm::vec3 target, bool awake, float time, float dt);

	glm::vec3 eye() const;      // the middle of the eye, from the foot
	glm::vec3 gaze() const;     // which way the eye looks
	std::vector<glm::mat4> skinning() const;

	// Its meshes in the bind pose, facing +z, in the palette's colours (world/props.h): the stalk and the flower, to be
	// drawn in the Painted material, and the eye, to be drawn in the Glowing one
	static PlantMesh MakeBody();
	static PlantMesh MakeEye();

private:
	float yaw_, lean_ = 0.0f, nod_;    // the lower bone's turn and lean; the upper bone's tilt (down when positive)
};

// The plants near the player, posed this frame
class Plants {
public:
	static constexpr float reach = 16.0f;    // metres from the player within which plants are brought to life

	struct Posed {
		PropKind kind;
		glm::mat4 model;                    // from the mesh's own space to the world's, measured from the floating origin
		std::vector<glm::mat4> skinning;
	};

	// Find the plants in the loaded chunks within `reach` of the eye (measured from the origin), and pose each: a
	// tendril reaches for the eye if it is within 2.5 m and in sight, and sways otherwise; a bloom watches the eye if it
	// is within 10 m and in sight, and dozes otherwise. Plants out of reach are forgotten.
	void update(const Maze &maze, glm::vec3 eye, float time, float dt);
	const std::vector<Posed> &posed() const { return posed_; }
	// Their bones, for the skeleton view: pairs of points, measured from the origin
	const std::vector<glm::vec3> &bones() const { return bones_; }

private:
	struct Living {
		Tendril tendril;
		WatcherBloom bloom = WatcherBloom(0.0f);
		glm::vec3 target = glm::vec3(0.0f, -1.0f, 0.0f);    // where the tendril reaches, smoothed
		float phase = 0.0f;                                 // so that no two sway alike
		bool seen = false;                                  // this frame
	};
	typedef std::tuple<int64_t, int64_t, int> Key;    // the chunk, and the prop's place in its layout's list
	std::map<Key, Living> living_;
	std::vector<Posed> posed_;
	std::vector<glm::vec3> bones_;
};
