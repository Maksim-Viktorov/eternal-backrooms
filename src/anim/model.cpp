#include <anim/model.h>

// tinygltf reads the file. Images are kept as they are in the file, and the renderer decodes them with the project's
// own stb_image (render/texture.h), so tinygltf needs no copy of stb_image or of its writer.
#define TINYGLTF_IMPLEMENTATION
#define TINYGLTF_NO_STB_IMAGE
#define TINYGLTF_NO_STB_IMAGE_WRITE
#include <tiny_gltf.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cstring>
#include <functional>

glm::mat4 Transform::matrix() const {
	return glm::translate(glm::mat4(1.0f), translation) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale);
}

int SkinnedModel::joint(const std::string &name) const {
	for (size_t j = 0; j < joints.size(); ++j) {
		if (joints[j].name == name) return (int)j;
	}
	return -1;
}

const Clip *SkinnedModel::clip(const std::string &name) const {
	for (const Clip &c : clips) {
		if (c.name == name) return &c;
	}
	return NULL;
}

namespace {

// tinygltf's image callback: keep the bytes as they are
bool KeepEncoded(tinygltf::Image *image, const int, std::string *, std::string *, int, int, const unsigned char *bytes,
	int size, void *) {
	image->image.assign(bytes, bytes + size);
	image->as_is = true;
	return true;
}

// An accessor's elements, `components` numbers each, as floats. Normalised integers become 0..1 (or -1..1), as glTF
// defines them; other integers keep their values. False if the accessor does not hold that many numbers an element.
bool ReadAccessor(const tinygltf::Model &m, int index, int components, std::vector<float> &out) {
	if (index < 0 || index >= (int)m.accessors.size()) return false;
	const tinygltf::Accessor &a = m.accessors[index];
	if (a.bufferView < 0 || a.sparse.isSparse || tinygltf::GetNumComponentsInType(a.type) != components) return false;
	const tinygltf::BufferView &view = m.bufferViews[a.bufferView];
	const int size = tinygltf::GetComponentSizeInBytes(a.componentType);
	const int stride = a.ByteStride(view);
	if (size <= 0 || stride <= 0) return false;
	const std::vector<unsigned char> &buffer = m.buffers[view.buffer].data;
	if (a.count > 0 && view.byteOffset + a.byteOffset + (a.count - 1) * stride + components * size > buffer.size()) return false;
	const unsigned char *data = buffer.data() + view.byteOffset + a.byteOffset;

	out.resize(a.count * components);
	for (size_t i = 0; i < a.count; ++i) {
		for (int c = 0; c < components; ++c) {
			const unsigned char *p = data + i * stride + c * size;
			float v = 0.0f;
			switch (a.componentType) {
			case TINYGLTF_COMPONENT_TYPE_FLOAT: std::memcpy(&v, p, 4); break;
			case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE: v = a.normalized ? *p / 255.0f : *p; break;
			case TINYGLTF_COMPONENT_TYPE_BYTE: {
				int8_t s;
				std::memcpy(&s, p, 1);
				v = a.normalized ? std::max(s / 127.0f, -1.0f) : s;
				break;
			}
			case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT: {
				uint16_t s;
				std::memcpy(&s, p, 2);
				v = a.normalized ? s / 65535.0f : s;
				break;
			}
			case TINYGLTF_COMPONENT_TYPE_SHORT: {
				int16_t s;
				std::memcpy(&s, p, 2);
				v = a.normalized ? std::max(s / 32767.0f, -1.0f) : s;
				break;
			}
			case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT: {
				uint32_t s;
				std::memcpy(&s, p, 4);
				v = (float)s;
				break;
			}
			default: return false;
			}
			out[i * components + c] = v;
		}
	}
	return true;
}

// A node's transform relative to its parent. A node may give it as a matrix instead; then it is taken apart, which
// works for the translation, rotation and positive scale that a joint has.
Transform NodeTransform(const tinygltf::Node &node) {
	Transform t;
	if (node.matrix.size() == 16) {
		glm::mat4 m = glm::make_mat4(node.matrix.data());
		t.translation = glm::vec3(m[3]);
		t.scale = glm::vec3(glm::length(glm::vec3(m[0])), glm::length(glm::vec3(m[1])), glm::length(glm::vec3(m[2])));
		t.rotation = glm::normalize(glm::quat_cast(glm::mat3(glm::vec3(m[0]) / t.scale.x, glm::vec3(m[1]) / t.scale.y, glm::vec3(m[2]) / t.scale.z)));
		return t;
	}
	if (node.translation.size() == 3) t.translation = glm::vec3(node.translation[0], node.translation[1], node.translation[2]);
	if (node.rotation.size() == 4) t.rotation = glm::quat((float)node.rotation[3], (float)node.rotation[0], (float)node.rotation[1], (float)node.rotation[2]);
	if (node.scale.size() == 3) t.scale = glm::vec3(node.scale[0], node.scale[1], node.scale[2]);
	return t;
}

}

bool LoadSkinnedModel(const std::string &path, SkinnedModel &model, std::string &error) {
	model = SkinnedModel();
	tinygltf::TinyGLTF loader;
	loader.SetImageLoader(KeepEncoded, NULL);
	tinygltf::Model m;
	std::string warning;
	const bool binary = path.size() >= 4 && path.compare(path.size() - 4, 4, ".glb") == 0;
	const bool read = binary ? loader.LoadBinaryFromFile(&m, &error, &warning, path) : loader.LoadASCIIFromFile(&m, &error, &warning, path);
	if (!read) {
		if (error.empty()) error = "could not read it";
		return false;
	}

	// The nodes with a skinned mesh, which must all follow the same joints
	int skinIndex = -1;
	std::vector<int> meshNodes;
	for (size_t n = 0; n < m.nodes.size(); ++n) {
		const tinygltf::Node &node = m.nodes[n];
		if (node.mesh < 0 || node.skin < 0) continue;
		if (skinIndex < 0) skinIndex = node.skin;
		else if (m.skins[node.skin].joints != m.skins[skinIndex].joints) {
			error = "its meshes follow different skeletons";
			return false;
		}
		meshNodes.push_back((int)n);
	}
	if (skinIndex < 0) {
		error = "it has no skinned mesh";
		return false;
	}
	const tinygltf::Skin &skin = m.skins[skinIndex];
	if (skin.joints.empty() || skin.joints.size() > 255) {
		error = "its skeleton has no joints, or more than 255";
		return false;
	}

	// The joints in the order of a walk down the node tree, so that parents come before their children
	std::vector<int> parentOf(m.nodes.size(), -1), jointOfNode(m.nodes.size(), -1);
	for (size_t n = 0; n < m.nodes.size(); ++n) {
		for (int child : m.nodes[n].children) parentOf[child] = (int)n;
	}
	for (size_t j = 0; j < skin.joints.size(); ++j) jointOfNode[skin.joints[j]] = (int)j;
	std::vector<int> order;    // the file's joint numbers, parents first
	std::function<void(int)> visit = [&](int node) {
		if (jointOfNode[node] >= 0) order.push_back(jointOfNode[node]);
		for (int child : m.nodes[node].children) visit(child);
	};
	for (size_t n = 0; n < m.nodes.size(); ++n) {
		if (parentOf[n] < 0) visit((int)n);
	}
	if (order.size() != skin.joints.size()) {
		error = "its skeleton is not a tree of nodes";
		return false;
	}
	std::vector<int> newIndex(skin.joints.size());
	for (size_t k = 0; k < order.size(); ++k) newIndex[order[k]] = (int)k;

	std::vector<float> inverseBinds;
	if (skin.inverseBindMatrices >= 0 && !ReadAccessor(m, skin.inverseBindMatrices, 16, inverseBinds)) {
		error = "its inverse bind matrices cannot be read";
		return false;
	}
	// A node's transform in the scene: its own, after those of all the nodes above it
	std::function<glm::mat4(int)> inScene = [&](int node) {
		return node < 0 ? glm::mat4(1.0f) : inScene(parentOf[node]) * NodeTransform(m.nodes[node]).matrix();
	};
	for (int fileJoint : order) {
		const int node = skin.joints[fileJoint], parentNode = parentOf[node];
		Joint joint;
		joint.name = m.nodes[node].name;
		joint.parent = parentNode >= 0 && jointOfNode[parentNode] >= 0 ? newIndex[jointOfNode[parentNode]] : -1;
		joint.rootParent = joint.parent < 0 ? inScene(parentNode) : glm::mat4(1.0f);
		joint.rest = NodeTransform(m.nodes[node]);
		joint.inverseBind = inverseBinds.empty() ? glm::mat4(1.0f) : glm::make_mat4(&inverseBinds[16 * (size_t)fileJoint]);
		model.joints.push_back(joint);
	}

	// The triangles of every skinned mesh, in the bind pose. The transform of a skinned mesh's own node is left out,
	// as glTF asks: the joints alone place it.
	int material = -1;
	for (int n : meshNodes) {
		for (const tinygltf::Primitive &primitive : m.meshes[m.nodes[n].mesh].primitives) {
			if (primitive.mode != TINYGLTF_MODE_TRIANGLES && primitive.mode != -1) continue;
			auto attribute = [&](const char *name) {
				auto it = primitive.attributes.find(name);
				return it == primitive.attributes.end() ? -1 : it->second;
			};
			std::vector<float> positions, normals, uvs, joints, weights, indices;
			if (!ReadAccessor(m, attribute("POSITION"), 3, positions) || !ReadAccessor(m, attribute("NORMAL"), 3, normals)
				|| !ReadAccessor(m, attribute("JOINTS_0"), 4, joints) || !ReadAccessor(m, attribute("WEIGHTS_0"), 4, weights)) {
				error = "a skinned mesh lacks positions, normals, joints or weights";
				return false;
			}
			const size_t count = positions.size() / 3;
			if (attribute("TEXCOORD_0") < 0) uvs.assign(count * 2, 0.0f);
			else if (!ReadAccessor(m, attribute("TEXCOORD_0"), 2, uvs)) {
				error = "a mesh's texture coordinates cannot be read";
				return false;
			}
			if (normals.size() != positions.size() || uvs.size() != count * 2 || joints.size() != count * 4 || weights.size() != count * 4) {
				error = "a mesh's attributes have different lengths";
				return false;
			}

			const uint32_t first = (uint32_t)model.vertices.size();
			for (size_t v = 0; v < count; ++v) {
				SkinnedVertex vertex;
				vertex.position = glm::vec3(positions[3 * v], positions[3 * v + 1], positions[3 * v + 2]);
				vertex.normal = glm::normalize(glm::vec3(normals[3 * v], normals[3 * v + 1], normals[3 * v + 2]));
				vertex.uv = glm::vec2(uvs[2 * v], uvs[2 * v + 1]);
				glm::vec4 w(weights[4 * v], weights[4 * v + 1], weights[4 * v + 2], weights[4 * v + 3]);
				for (int k = 0; k < 4; ++k) {
					const int j = (int)joints[4 * v + k];
					if (j < 0 || j >= (int)skin.joints.size()) {
						error = "a vertex follows a joint the skeleton does not have";
						return false;
					}
					vertex.joints[k] = (uint8_t)newIndex[j];
				}
				const float sum = w.x + w.y + w.z + w.w;
				vertex.weights = sum > 0.0f ? w / sum : glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
				model.vertices.push_back(vertex);
			}
			if (primitive.indices < 0) {
				for (size_t v = 0; v < count; ++v) model.indices.push_back(first + (uint32_t)v);
			} else if (!ReadAccessor(m, primitive.indices, 1, indices)) {
				error = "a mesh's indices cannot be read";
				return false;
			} else {
				for (float i : indices) model.indices.push_back(first + (uint32_t)i);
			}
			if (material < 0) material = primitive.material;
		}
	}
	if (model.indices.empty()) {
		error = "its skinned meshes have no triangles";
		return false;
	}

	// The colour of the first mesh's material, and its texture
	if (material >= 0) {
		const tinygltf::PbrMetallicRoughness &pbr = m.materials[material].pbrMetallicRoughness;
		model.baseColour = glm::vec4(pbr.baseColorFactor[0], pbr.baseColorFactor[1], pbr.baseColorFactor[2], pbr.baseColorFactor[3]);
		const int texture = pbr.baseColorTexture.index;
		if (texture >= 0 && m.textures[texture].source >= 0) model.image = m.images[m.textures[texture].source].image;
	}

	// The clips, of the joints only. A cubic spline's keyframes hold an in-tangent, the value and an out-tangent;
	// only the values are kept, joined by straight lines.
	for (const tinygltf::Animation &animation : m.animations) {
		Clip clip;
		clip.name = animation.name;
		for (const tinygltf::AnimationChannel &c : animation.channels) {
			if (c.target_node < 0 || jointOfNode[c.target_node] < 0) continue;
			Channel channel;
			if (c.target_path == "translation") channel.path = Channel::Translation;
			else if (c.target_path == "rotation") channel.path = Channel::Rotation;
			else if (c.target_path == "scale") channel.path = Channel::Scale;
			else continue;
			const tinygltf::AnimationSampler &sampler = animation.samplers[c.sampler];
			channel.joint = newIndex[jointOfNode[c.target_node]];
			channel.step = sampler.interpolation == "STEP";
			const bool cubic = sampler.interpolation == "CUBICSPLINE";
			const int components = channel.path == Channel::Rotation ? 4 : 3;
			std::vector<float> values;
			if (!ReadAccessor(m, sampler.input, 1, channel.times) || !ReadAccessor(m, sampler.output, components, values)
				|| channel.times.empty() || values.size() != channel.times.size() * components * (cubic ? 3 : 1)) {
				error = "the clip " + clip.name + " cannot be read";
				return false;
			}
			for (size_t k = 0; k < channel.times.size(); ++k) {
				const float *v = &values[(cubic ? 3 * k + 1 : k) * components];
				channel.values.push_back(glm::vec4(v[0], v[1], v[2], components == 4 ? v[3] : 0.0f));
			}
			clip.duration = std::max(clip.duration, channel.times.back());
			clip.channels.push_back(channel);
		}
		model.clips.push_back(clip);
	}
	return true;
}
