#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <string>
#include <vector>

// A skinned model from a glTF 2.0 file (.gltf or .glb), read with tinygltf: its triangles, the skeleton that moves
// them, and its animation clips.
//
// Linear blend skinning (Magnenat-Thalmann et al. 1988): each vertex follows up to four joints of the skeleton, by
// weights that add up to 1. A joint's skinning matrix takes a point from where it was when the mesh was bound to the
// skeleton (the bind pose) to where the joint has carried it: the joint's transform now, times the inverse of its
// transform in the bind pose (the inverse bind matrix, which the file gives).

struct SkinnedVertex {
	glm::vec3 position;    // in the bind pose, in the file's units
	glm::vec3 normal;
	glm::vec2 uv;
	uint8_t joints[4];     // the joints it follows, as indices into SkinnedModel::joints
	glm::vec4 weights;     // how much it follows each, adding up to 1
};

// A joint's transform relative to its parent: a translation, a rotation and a scale, applied scale first
struct Transform {
	glm::vec3 translation = glm::vec3(0.0f);
	glm::quat rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
	glm::vec3 scale = glm::vec3(1.0f);

	glm::mat4 matrix() const;
};

struct Joint {
	std::string name;
	int parent;              // the parent joint's index, always lower than this one's; -1 for a root
	glm::mat4 rootParent;    // for a root: the transform of the nodes it hangs from, which no clip moves
	Transform rest;          // where it is when no clip moves it
	glm::mat4 inverseBind;
};

// A clip's keyframes for one joint's translation, rotation or scale
struct Channel {
	enum Path { Translation, Rotation, Scale };
	int joint;
	Path path;
	bool step;                        // each value holds until the next keyframe (STEP); else LINEAR
	std::vector<float> times;         // seconds, increasing
	std::vector<glm::vec4> values;    // (x, y, z) for a translation or scale; a rotation's quaternion as (x, y, z, w)
};

struct Clip {
	std::string name;
	float duration = 0.0f;    // seconds: the last keyframe's time
	std::vector<Channel> channels;
};

struct SkinnedModel {
	std::vector<SkinnedVertex> vertices;
	std::vector<uint32_t> indices;       // three per triangle
	std::vector<Joint> joints;           // parents before their children
	std::vector<Clip> clips;
	std::vector<uint8_t> image;          // the base colour texture, still encoded (PNG or JPEG); empty if there is none
	glm::vec4 baseColour = glm::vec4(1.0f);

	int joint(const std::string &name) const;            // a joint's index, or -1
	const Clip *clip(const std::string &name) const;     // NULL if there is no clip of that name
};

// Load the skinned meshes of a glTF file. All of them must follow the same skeleton (one skin, or several with the
// same joints). False, with the reason in `error`, if the file cannot be read or is not such a model.
bool LoadSkinnedModel(const std::string &path, SkinnedModel &model, std::string &error);
