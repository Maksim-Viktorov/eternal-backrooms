// Tests for skeletal animation (src/anim/): the glTF loader on the monster's model, sampling and blending clips,
// the feet staying planted when a clip is played at the speed it was made for, fading from walking to running and
// back without a jump, and CCD.
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <anim/model.h>
#include <anim/pose.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <string>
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

static float Distance(glm::quat a, glm::quat b) {
	return std::min(glm::length(glm::vec4(a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w)),
		glm::length(glm::vec4(a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w)));
}

// The monster's model loads whole: its skeleton is a tree with parents first, every vertex's weights add up to 1, the
// clips the monster needs are there, and in the rest pose it stands on the floor, about 1.2 m tall
static void TestLoad(const SkinnedModel &model) {
	CHECK(model.joints.size() == 50);
	CHECK(model.indices.size() == 3 * 7822);
	for (size_t j = 0; j < model.joints.size(); ++j) CHECK(model.joints[j].parent < (int)j);
	CHECK(model.joint("Foot.L") >= 0 && model.joint("Foot.R") >= 0 && model.joint("Head") >= 0);
	for (const char *name : { "Idle", "Walk", "Run_Arms", "Punch", "Crawl" }) CHECK(model.clip(name) != NULL);
	CHECK(model.image.size() > 8 && model.image[1] == 'P' && model.image[2] == 'N' && model.image[3] == 'G');

	float worstWeights = 0.0f;
	for (const SkinnedVertex &v : model.vertices) {
		worstWeights = std::max(worstWeights, std::fabs(v.weights.x + v.weights.y + v.weights.z + v.weights.w - 1.0f));
		for (int k = 0; k < 4; ++k) CHECK(v.joints[k] < model.joints.size());
	}
	CHECK(worstWeights < 1e-5f);

	// Skinned in the rest pose: the box round the mesh
	std::vector<glm::mat4> global, skinning;
	JointTransforms(model, RestPose(model), global);
	SkinningMatrices(model, global, skinning);
	glm::vec3 lo(1e9f), hi(-1e9f);
	for (const SkinnedVertex &v : model.vertices) {
		glm::vec3 p, n;
		SkinVertex(v, skinning, p, n);
		lo = glm::min(lo, p);
		hi = glm::max(hi, p);
	}
	std::cout << "Monster: " << model.vertices.size() << " vertices, " << model.indices.size() / 3 << " triangles, "
	          << model.joints.size() << " joints, " << model.clips.size() << " clips; in the rest pose from (" << lo.x << ", "
	          << lo.y << ", " << lo.z << ") to (" << hi.x << ", " << hi.y << ", " << hi.z << ") m" << std::endl;
	CHECK(std::fabs(lo.y) < 0.03f);                  // on the floor
	CHECK(hi.y - lo.y > 1.0f && hi.y - lo.y < 1.4f);  // and as tall as the file makes it
}

// Slerp: its ends are the two rotations, halfway between two turns about one axis is the turn by half the angle, it
// stays a unit quaternion, and it takes the shorter way whichever of q and -q it is given
static void TestSlerp() {
	const glm::vec3 up(0.0f, 1.0f, 0.0f);
	const glm::quat a = glm::angleAxis(0.3f, up), b = glm::angleAxis(1.9f, up);
	CHECK(Distance(Slerp(a, b, 0.0f), a) < 1e-6f);
	CHECK(Distance(Slerp(a, b, 1.0f), b) < 1e-5f);
	CHECK(Distance(Slerp(a, b, 0.5f), glm::angleAxis(1.1f, up)) < 1e-5f);
	CHECK(Distance(Slerp(a, b, 0.25f), glm::angleAxis(0.7f, up)) < 1e-5f);
	CHECK(Distance(Slerp(a, -b, 0.25f), glm::angleAxis(0.7f, up)) < 1e-5f);
	const glm::quat c = glm::angleAxis(2.0f, glm::normalize(glm::vec3(1.0f, 2.0f, -0.5f)));
	for (float w = 0.0f; w <= 1.0f; w += 0.1f) CHECK(std::fabs(glm::length(Slerp(a, c, w)) - 1.0f) < 1e-5f);
	// Nearly the same rotation: no division by sin(0)
	const glm::quat d = Slerp(a, glm::angleAxis(0.3f + 1e-6f, up), 0.5f);
	CHECK(!std::isnan(d.w) && Distance(d, a) < 1e-5f);
}

// Sampling: at a keyframe a channel gives that keyframe's value, halfway to the next it gives the value halfway, and a
// looping clip repeats after its duration; blending two poses gives each at its end
static void TestSampling(const SkinnedModel &model) {
	const Clip &walk = *model.clip("Walk");
	const Channel *translation = NULL;
	for (const Channel &c : walk.channels) {
		if (c.path == Channel::Translation && c.times.size() > 3) translation = &c;
	}
	CHECK(translation != NULL);
	if (translation == NULL) return;
	const Channel &c = *translation;
	SkeletonPose pose = RestPose(model);
	SampleClip(walk, c.times[2], true, pose);
	CHECK(glm::length(pose[c.joint].translation - glm::vec3(c.values[2])) < 1e-6f);
	SampleClip(walk, 0.5f * (c.times[2] + c.times[3]), true, pose);
	CHECK(glm::length(pose[c.joint].translation - 0.5f * glm::vec3(c.values[2] + c.values[3])) < 1e-6f);

	SkeletonPose once = RestPose(model), again = RestPose(model);
	SampleClip(walk, 0.37f, true, once);
	SampleClip(walk, 0.37f + 3.0f * walk.duration, true, again);
	float worst = 0.0f;
	for (size_t j = 0; j < once.size(); ++j) {
		worst = std::max(worst, glm::length(once[j].translation - again[j].translation));
		worst = std::max(worst, Distance(once[j].rotation, again[j].rotation));
	}
	CHECK(worst < 1e-4f);

	SkeletonPose run = RestPose(model), blend;
	SampleClip(*model.clip("Run_Arms"), 0.2f, true, run);
	BlendPoses(once, run, 0.0f, blend);
	for (size_t j = 0; j < once.size(); ++j) CHECK(Distance(blend[j].rotation, once[j].rotation) < 1e-5f);
	BlendPoses(once, run, 1.0f, blend);
	for (size_t j = 0; j < once.size(); ++j) CHECK(Distance(blend[j].rotation, run[j].rotation) < 1e-5f);
}

// The model's locomotion clips are made in place: over a whole cycle the body comes back to where it started, so the
// program can move the monster itself without the clip pulling it along too
static void TestInPlace(const SkinnedModel &model) {
	const int body = model.joint("Body");
	for (const char *name : { "Walk", "Run_Arms" }) {
		const Clip &clip = *model.clip(name);
		SkeletonPose pose = RestPose(model);
		std::vector<glm::mat4> global;
		SampleClip(clip, 0.0f, false, pose);
		JointTransforms(model, pose, global);
		const glm::vec3 start(global[body][3]);
		SampleClip(clip, clip.duration, false, pose);
		JointTransforms(model, pose, global);
		const glm::vec3 end(global[body][3]);
		std::cout << name << ": the body drifts " << 100.0f * glm::length(glm::vec2(end.x - start.x, end.z - start.z)) << " cm in a cycle" << std::endl;
		CHECK(glm::length(glm::vec2(end.x - start.x, end.z - start.z)) < 0.01f);
	}
}

// Moved by its stride, a locomotion clip keeps each planted foot still on the floor; moved at a steady speed instead,
// even the clip's own average speed, the lurching walk's planted feet slide. Returns how fast a planted foot moves
// over the floor, on average, as a share of the body's average speed.
static float PlantedSlide(const SkinnedModel &model, const Clip &clip, const std::vector<int> &feet, bool byStride) {
	const Stride stride = MeasureStride(model, clip, feet);
	const float rate = 1.7f;    // any rate: the clip and the body's movement speed up together
	const float averageSpeed = stride.length() / clip.duration * rate;
	SkeletonPose pose = RestPose(model);
	std::vector<glm::mat4> global;
	const int steps = 400;
	const float dt = 2.0f * clip.duration / rate / steps;    // two cycles
	float slide = 0.0f;
	int planted = 0;
	for (size_t f = 0; f < feet.size(); ++f) {
		float lowest = 1e9f, highest = -1e9f;
		std::vector<glm::vec3> world(steps + 1);
		for (int i = 0; i <= steps; ++i) {
			const float t = i * dt;
			SampleClip(clip, t * rate, true, pose);
			JointTransforms(model, pose, global);
			const glm::vec3 p(global[feet[f]][3]);
			const float gone = byStride ? stride.between(0.0f, t * rate) : averageSpeed * t;    // carried along by the program
			world[i] = p + glm::vec3(stride.heading.x, 0.0f, stride.heading.y) * gone;
			lowest = std::min(lowest, p.y);
			highest = std::max(highest, p.y);
		}
		const float cut = lowest + 0.15f * (highest - lowest);
		for (int i = 0; i < steps; ++i) {
			if (world[i].y > cut || world[i + 1].y > cut) continue;
			// Skip the step across the loop's wrap, where the clip jumps from its end to its start
			if (std::floor(i * dt * rate / clip.duration) != std::floor((i + 1) * dt * rate / clip.duration)) continue;
			slide += glm::length(glm::vec2(world[i + 1].x - world[i].x, world[i + 1].z - world[i].z)) / dt;
			++planted;
		}
	}
	return planted > 0 ? slide / planted / averageSpeed : 1.0f;
}

static void TestFeetStayPlanted(const SkinnedModel &model) {
	const std::vector<int> feet = { model.joint("Foot.L"), model.joint("Foot.R") };
	for (const char *name : { "Walk", "Run_Arms" }) {
		const Clip &clip = *model.clip(name);
		const Stride stride = MeasureStride(model, clip, feet);
		const float pinned = PlantedSlide(model, clip, feet, true);
		const float steady = PlantedSlide(model, clip, feet, false);
		std::cout << name << ": a cycle carries the body " << stride.length() << " m towards (" << stride.heading.x << ", "
		          << stride.heading.y << "), " << stride.length() / clip.duration << " m/s at the clip's own rate; a planted foot slides at "
		          << 100.0f * pinned << "% of the body's speed when moved by the stride, " << 100.0f * steady << "% at a steady speed" << std::endl;
		CHECK(stride.length() > 0.2f);
		CHECK(pinned < 0.15f);    // what is left is mostly while both feet are down, which the clip moves at different speeds
		CHECK(steady > 2.0f * pinned);
	}
}

// The Hollow breaking into a run and slowing to a walk again, as Monster plays them: each clip at the rate that makes
// its stride carry the body at 1 or 3 m/s, faded over 0.35 s. A pop would be a joint jumping further in a frame of the
// fade than running moves it anyway. Only the joints the mesh follows count: the rig's IK targets move no vertex.
static void TestFades(const SkinnedModel &model) {
	const std::vector<int> feet = { model.joint("Foot.L"), model.joint("Foot.R") };
	const Clip &walk = *model.clip("Walk"), &run = *model.clip("Run_Arms");
	const Stride walkStride = MeasureStride(model, walk, feet), runStride = MeasureStride(model, run, feet);
	std::vector<bool> seen(model.joints.size(), false);
	for (const SkinnedVertex &v : model.vertices)
		for (int k = 0; k < 4; ++k)
			if (v.weights[k] > 0.0f) seen[v.joints[k]] = true;

	// Metres per model unit, as Monster scales the model to 2.1 m tall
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
	const float scale = 2.1f / (highest - lowest);

	// Plays a clip for a while at a speed in metres a second; returns the furthest a joint moved in a frame
	Animator animator(model);
	const float dt = 1.0f / 60.0f;
	std::vector<glm::vec3> last;
	auto play = [&](const Clip &clip, const Stride &stride, float speed, float seconds) {
		const float rate = speed / (stride.length() / stride.duration * scale);
		float furthest = 0.0f;
		for (long frame = 0; frame < std::lround(seconds / dt); ++frame) {
			animator.play(&clip, &stride, true, 0.35f);
			animator.advance(dt, rate);
			animator.matrices(global, skinning);
			std::vector<glm::vec3> now(global.size());
			for (size_t j = 0; j < global.size(); ++j) {
				now[j] = glm::vec3(global[j][3]) * scale;
				if (seen[j] && !last.empty()) furthest = std::max(furthest, glm::length(now[j] - last[j]));
			}
			last = now;
		}
		return furthest;
	};
	play(walk, walkStride, 1.0f, 3.0f);
	const float toRun = play(run, runStride, 3.0f, 0.5f);
	const float running = play(run, runStride, 3.0f, 3.0f);
	const float toWalk = play(walk, walkStride, 1.0f, 0.5f);
	std::cout << "Fades: the furthest a joint moves in a frame is " << 100.0f * toRun << " cm breaking into a run, "
	          << 100.0f * toWalk << " cm slowing to a walk, and " << 100.0f * running << " cm running" << std::endl;
	CHECK(toRun < 1.1f * running);
	CHECK(toWalk < 1.1f * running);
}

// CCD bends a chain so its tip reaches a target within reach, keeping every segment's length; and points it at a
// target beyond reach
static void TestCcd() {
	std::vector<glm::vec3> chain;
	for (int i = 0; i <= 8; ++i) chain.push_back(glm::vec3(0.0f, -0.2f * i, 0.0f));
	std::vector<glm::vec3> reach = chain;
	const glm::vec3 near(0.6f, -1.1f, 0.4f);
	SolveCcd(reach, near, 12, 0.3f);
	CHECK(glm::length(reach.back() - near) < 0.01f);
	for (size_t i = 0; i + 1 < reach.size(); ++i) CHECK(std::fabs(glm::length(reach[i + 1] - reach[i]) - 0.2f) < 1e-4f);

	std::vector<glm::vec3> far = chain;
	const glm::vec3 away(3.0f, -0.5f, 0.0f);
	SolveCcd(far, away, 12, 0.3f);
	const float angle = std::acos(glm::clamp(glm::dot(glm::normalize(far.back()), glm::normalize(away)), -1.0f, 1.0f));
	CHECK(angle < glm::radians(5.0f));
	for (size_t i = 0; i + 1 < far.size(); ++i) CHECK(std::fabs(glm::length(far[i + 1] - far[i]) - 0.2f) < 1e-4f);
	std::cout << "CCD: the tip ends " << 100.0f * glm::length(reach.back() - near) << " cm from a target in reach, and "
	          << glm::degrees(angle) << " degrees off one out of reach" << std::endl;
}

int main() {
	SkinnedModel model;
	std::string error;
	if (!LoadSkinnedModel(PROJECT_DIR "/assets/models/monster.glb", model, error)) {
		std::cerr << "Could not load the monster: " << error << std::endl;
		return 1;
	}
	TestLoad(model);
	TestSlerp();
	TestSampling(model);
	TestInPlace(model);
	TestFeetStayPlanted(model);
	TestFades(model);
	TestCcd();
	if (failures == 0) std::cout << "All animation tests passed" << std::endl;
	return failures == 0 ? 0 : 1;
}
