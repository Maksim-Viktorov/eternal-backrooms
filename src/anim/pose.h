#pragma once

#include <anim/model.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <vector>

// Poses: where every joint of a skeleton is, sampled from clips and blended, and the matrices that skin a mesh to them.
//
// Clips are blended joint by joint, as translations, rotations and scales, before any matrix is made: blending
// matrices instead would mix rotations linearly, which shrinks and shears what lies between two of them.

// Every joint's transform relative to its parent, in the order of SkinnedModel::joints
typedef std::vector<Transform> SkeletonPose;

// The pose that no clip moves
SkeletonPose RestPose(const SkinnedModel &model);

// A clip at `time` seconds: wrapped round its duration if `loop`, else held at its end. The joints the clip moves are
// set from its keyframes, interpolated linearly (rotations spherically); the others keep what `pose` had.
void SampleClip(const Clip &clip, float time, bool loop, SkeletonPose &pose);

// Spherical linear interpolation (Shoemake 1985) the shorter way round: from a (w = 0) to b (w = 1) at an even
// angular speed, staying a unit quaternion
glm::quat Slerp(glm::quat a, glm::quat b, float w);

// A blend of two poses of the same skeleton, w = 0 giving a and w = 1 giving b: translations and scales are
// interpolated linearly, rotations with Slerp
void BlendPoses(const SkeletonPose &a, const SkeletonPose &b, float w, SkeletonPose &out);

// Each joint's transform in the model's space: its parent's, then its own (a root's parent being the nodes above it)
void JointTransforms(const SkinnedModel &model, const SkeletonPose &pose, std::vector<glm::mat4> &global);

// The skinning matrices: each joint's transform times its inverse bind matrix
void SkinningMatrices(const SkinnedModel &model, const std::vector<glm::mat4> &global, std::vector<glm::mat4> &skinning);

// A vertex skinned on the CPU, as shaders/skinned.vert skins it on the GPU: its position and normal in the model's space
void SkinVertex(const SkinnedVertex &vertex, const std::vector<glm::mat4> &skinning, glm::vec3 &position, glm::vec3 &normal);

// How a locomotion clip carries its body over the ground, measured from its feet. While a foot is planted (within 15%
// of its lift above its lowest point), the body must move over the floor exactly as fast as the foot moves back under
// it, so that the foot stays where it is on the floor; while no foot is planted, as in a run's leaps, the body keeps
// its average speed while planted. A clip's stance need not be even: a lurching walk surges and slows, and the body
// moved by its stride surges with it, so the planted foot never slides.
struct Stride {
	glm::vec2 heading = glm::vec2(0.0f, 1.0f);    // the way the body moves, in the model's space (x and z)
	float duration = 0.0f;                        // the clip's
	std::vector<float> distance;                  // how far the body has gone at even steps through the clip

	float length() const { return distance.empty() ? 0.0f : distance.back(); }    // how far one cycle carries it

	// How far the body goes from clip time a to clip time b, which may be cycles later (the clip loops)
	float between(float a, float b) const;
};
Stride MeasureStride(const SkinnedModel &model, const Clip &clip, const std::vector<int> &feet);

// Cyclic coordinate descent (Wang and Chen 1991): bend a chain of points, its joints from the root to the tip, so that
// the tip comes nearer `target`. Each pass turns the part of the chain beyond each joint about that joint, from the
// joint nearest the tip back to the root, by the turn that points the tip at the target from there, but by at most
// maxTurn radians, so the chain bends gradually and stays smooth. The segments keep their lengths.
void SolveCcd(std::vector<glm::vec3> &points, glm::vec3 target, int passes, float maxTurn);

// Plays a model's clips on one character: the clip it plays now, cross-faded from the one before, at a rate the
// character chooses. A locomotion clip comes with its stride, which turns how far the clip has played into how far the
// character moves, so its feet stay planted.
class Animator {
public:
	explicit Animator(const SkinnedModel &model);

	// Stop playing: the rest pose, with nothing to fade from
	void reset();

	// Switch to a clip, fading the one playing now out over `fade` seconds. Playing the clip that plays already
	// changes nothing, unless it does not loop and has finished: then it starts again.
	void play(const Clip *clip, const Stride *stride, bool loop, float fade);

	// Move on by dt seconds, the clip running at `rate` times its own speed, and one fading out at the rate it last
	// had, so that a run fading into a walk keeps its pace. Returns how far the body moved over the ground, in the
	// model's units (during a fade, the two clips' strides blended as their poses are).
	float advance(float dt, float rate);

	// The blended pose's skinning matrices, and its joints' transforms in the model's space
	void matrices(std::vector<glm::mat4> &global, std::vector<glm::mat4> &skinning) const;

	const Clip *clip() const { return now_.clip; }
	float time() const { return now_.time; }                  // seconds into the clip playing now
	bool finished() const;                                     // a clip that does not loop has reached its end

private:
	struct Playing {
		const Clip *clip = NULL;
		const Stride *stride = NULL;
		bool loop = true;
		float time = 0.0f;
		float rate = 1.0f;    // times the clip's own speed, as it last moved on
	};

	const SkinnedModel &model_;
	Playing now_, before_;
	float fade_ = 0.0f, faded_ = 0.0f;    // how long the fade lasts, and how far it has gone
};
