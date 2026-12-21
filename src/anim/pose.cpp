#include <anim/pose.h>

#include <algorithm>
#include <cmath>

SkeletonPose RestPose(const SkinnedModel &model) {
	SkeletonPose pose(model.joints.size());
	for (size_t j = 0; j < model.joints.size(); ++j) pose[j] = model.joints[j].rest;
	return pose;
}

glm::quat Slerp(glm::quat a, glm::quat b, float w) {
	float d = glm::dot(a, b);
	if (d < 0.0f) {    // q and -q are the same rotation; of the two, take the one nearer a, so the turn is the shorter
		b = -b;
		d = -d;
	}
	if (d > 0.9995f) return glm::normalize(a * (1.0f - w) + b * w);    // nearly equal: a straight line is as good, and
	                                                                    // avoids dividing by sin(0)
	const float angle = std::acos(d), s = std::sin(angle);
	return a * (std::sin((1.0f - w) * angle) / s) + b * (std::sin(w * angle) / s);
}

void SampleClip(const Clip &clip, float time, bool loop, SkeletonPose &pose) {
	if (clip.duration > 0.0f) time = loop ? time - clip.duration * std::floor(time / clip.duration) : std::min(time, clip.duration);
	for (const Channel &c : clip.channels) {
		// The keyframe at or before `time` (the first one, before it begins), and how far it is towards the next
		size_t k = std::upper_bound(c.times.begin(), c.times.end(), time) - c.times.begin();
		k = k == 0 ? 0 : k - 1;
		const bool between = !c.step && k + 1 < c.times.size() && time > c.times[k];
		const float f = between ? glm::clamp((time - c.times[k]) / (c.times[k + 1] - c.times[k]), 0.0f, 1.0f) : 0.0f;
		const glm::vec4 a = c.values[k], b = between ? c.values[k + 1] : a;
		Transform &t = pose[c.joint];
		if (c.path == Channel::Rotation) {
			t.rotation = glm::normalize(Slerp(glm::quat(a.w, a.x, a.y, a.z), glm::quat(b.w, b.x, b.y, b.z), f));
		} else if (c.path == Channel::Translation) {
			t.translation = glm::vec3(glm::mix(a, b, f));
		} else {
			t.scale = glm::vec3(glm::mix(a, b, f));
		}
	}
}

void BlendPoses(const SkeletonPose &a, const SkeletonPose &b, float w, SkeletonPose &out) {
	out.resize(a.size());
	for (size_t j = 0; j < a.size(); ++j) {
		out[j].translation = glm::mix(a[j].translation, b[j].translation, w);
		out[j].rotation = Slerp(a[j].rotation, b[j].rotation, w);
		out[j].scale = glm::mix(a[j].scale, b[j].scale, w);
	}
}

void JointTransforms(const SkinnedModel &model, const SkeletonPose &pose, std::vector<glm::mat4> &global) {
	global.resize(model.joints.size());
	for (size_t j = 0; j < model.joints.size(); ++j) {
		const Joint &joint = model.joints[j];
		global[j] = (joint.parent < 0 ? joint.rootParent : global[joint.parent]) * pose[j].matrix();
	}
}

void SkinningMatrices(const SkinnedModel &model, const std::vector<glm::mat4> &global, std::vector<glm::mat4> &skinning) {
	skinning.resize(model.joints.size());
	for (size_t j = 0; j < model.joints.size(); ++j) skinning[j] = global[j] * model.joints[j].inverseBind;
}

void SkinVertex(const SkinnedVertex &vertex, const std::vector<glm::mat4> &skinning, glm::vec3 &position, glm::vec3 &normal) {
	const glm::mat4 m = vertex.weights.x * skinning[vertex.joints[0]] + vertex.weights.y * skinning[vertex.joints[1]]
		+ vertex.weights.z * skinning[vertex.joints[2]] + vertex.weights.w * skinning[vertex.joints[3]];
	position = glm::vec3(m * glm::vec4(vertex.position, 1.0f));
	normal = glm::normalize(glm::mat3(m) * vertex.normal);
}

float Stride::between(float a, float b) const {
	if (duration <= 0.0f || distance.size() < 2) return 0.0f;
	// How far from the clip's start, at time t of a clip that keeps looping
	auto from = [this](float t) {
		const float cycles = std::floor(t / duration);
		const float x = (t - cycles * duration) / duration * (distance.size() - 1);
		const size_t i = std::min((size_t)x, distance.size() - 2);
		return cycles * length() + glm::mix(distance[i], distance[i + 1], x - i);
	};
	return from(b) - from(a);
}

Stride MeasureStride(const SkinnedModel &model, const Clip &clip, const std::vector<int> &feet) {
	// Where each foot is through the clip, in the model's space
	const int samples = 120;
	const float dt = clip.duration / samples;
	SkeletonPose pose = RestPose(model);
	std::vector<glm::mat4> global;
	std::vector<std::vector<glm::vec3>> track(feet.size(), std::vector<glm::vec3>(samples + 1));
	for (int i = 0; i <= samples; ++i) {
		SampleClip(clip, i * dt, false, pose);
		JointTransforms(model, pose, global);
		for (size_t f = 0; f < feet.size(); ++f) track[f][i] = glm::vec3(global[feet[f]][3]);
	}

	// When each foot is planted: within 15% of its lift above its lowest point, at both ends of a step
	std::vector<std::vector<bool>> planted(feet.size(), std::vector<bool>(samples, false));
	glm::vec2 back(0.0f);    // how far planted feet moved under the body, all told
	for (size_t f = 0; f < feet.size(); ++f) {
		float lowest = track[f][0].y, highest = track[f][0].y;
		for (const glm::vec3 &p : track[f]) {
			lowest = std::min(lowest, p.y);
			highest = std::max(highest, p.y);
		}
		const float cut = lowest + 0.15f * (highest - lowest);
		for (int i = 0; i < samples; ++i) {
			planted[f][i] = track[f][i].y <= cut && track[f][i + 1].y <= cut;
			if (planted[f][i]) back += glm::vec2(track[f][i + 1].x - track[f][i].x, track[f][i + 1].z - track[f][i].z);
		}
	}

	Stride stride;
	stride.duration = clip.duration;
	if (glm::length(back) > 0.0f) stride.heading = -glm::normalize(back);

	// Each step's distance: as far as the planted feet went back (their average, if both are down), or, with no foot
	// down, the average of the steps with one
	std::vector<float> step(samples, -1.0f);
	float sum = 0.0f;
	int counted = 0;
	for (int i = 0; i < samples; ++i) {
		float moved = 0.0f;
		int down = 0;
		for (size_t f = 0; f < feet.size(); ++f) {
			if (!planted[f][i]) continue;
			moved -= glm::dot(glm::vec2(track[f][i + 1].x - track[f][i].x, track[f][i + 1].z - track[f][i].z), stride.heading);
			++down;
		}
		if (down == 0) continue;
		step[i] = std::max(moved / down, 0.0f);
		sum += step[i];
		++counted;
	}
	stride.distance.assign(samples + 1, 0.0f);
	for (int i = 0; i < samples; ++i) stride.distance[i + 1] = stride.distance[i] + (step[i] >= 0.0f ? step[i] : (counted > 0 ? sum / counted : 0.0f));
	return stride;
}

void SolveCcd(std::vector<glm::vec3> &points, glm::vec3 target, int passes, float maxTurn) {
	if (points.size() < 2) return;
	const size_t tip = points.size() - 1;
	for (int pass = 0; pass < passes; ++pass) {
		for (size_t i = tip; i-- > 0;) {
			const glm::vec3 toTip = points[tip] - points[i], toTarget = target - points[i];
			const glm::vec3 axis = glm::cross(toTip, toTarget);
			const float axisLength = glm::length(axis);
			if (axisLength < 1e-9f) continue;    // already pointing at it (or straight away, where no turn is the right one)
			const float angle = std::atan2(axisLength, glm::dot(toTip, toTarget));
			const glm::quat turn = glm::angleAxis(std::min(angle, maxTurn), axis / axisLength);
			for (size_t k = i + 1; k <= tip; ++k) points[k] = points[i] + turn * (points[k] - points[i]);
		}
	}
}

Animator::Animator(const SkinnedModel &model) : model_(model) {}

void Animator::reset() {
	now_ = before_ = Playing();
	fade_ = faded_ = 0.0f;
}

void Animator::play(const Clip *clip, const Stride *stride, bool loop, float fade) {
	if (clip == now_.clip && !finished()) return;
	before_ = now_;
	now_ = Playing();
	now_.clip = clip;
	now_.stride = stride;
	now_.loop = loop;
	fade_ = before_.clip != NULL ? fade : 0.0f;
	faded_ = 0.0f;
}

bool Animator::finished() const {
	return now_.clip != NULL && !now_.loop && now_.time >= now_.clip->duration;
}

float Animator::advance(float dt, float rate) {
	// How far a clip's stride carries the body as it plays on from where it is
	auto step = [&](Playing &p, float r) {
		if (p.clip == NULL) return 0.0f;
		const float from = p.time;
		p.rate = r;
		p.time += dt * r;
		if (!p.loop) p.time = std::min(p.time, p.clip->duration);
		return p.stride != NULL ? p.stride->between(from, p.time) : 0.0f;
	};
	const float movedBefore = step(before_, before_.rate), movedNow = step(now_, rate);
	faded_ += dt;
	const float w = fade_ > 0.0f ? std::min(faded_ / fade_, 1.0f) : 1.0f;
	return glm::mix(movedBefore, movedNow, w);
}

void Animator::matrices(std::vector<glm::mat4> &global, std::vector<glm::mat4> &skinning) const {
	SkeletonPose pose = RestPose(model_);
	if (now_.clip != NULL) SampleClip(*now_.clip, now_.time, now_.loop, pose);
	const float w = fade_ > 0.0f ? std::min(faded_ / fade_, 1.0f) : 1.0f;
	if (before_.clip != NULL && w < 1.0f) {
		SkeletonPose old = RestPose(model_);
		SampleClip(*before_.clip, before_.time, before_.loop, old);
		BlendPoses(old, pose, w, pose);
	}
	JointTransforms(model_, pose, global);
	SkinningMatrices(model_, global, skinning);
}
