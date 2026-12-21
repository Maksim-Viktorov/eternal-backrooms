#include <render/renderer.h>

#include <render/gl_helpers.h>
#include <render/texture.h>
#include <world/props.h>
#include <world/world.h>

#include <algorithm>
#include <cmath>
#include <cstddef>

#include <glm/gtc/matrix_transform.hpp>
#include <stb/stb_image.h>    // its implementation is in render/texture.cpp

#include <iostream>
#include <string>
#include <vector>

// How bright the picture is made before tone mapping

// The light a ceiling panel gives off at full brightness: a warm white fluorescent tube, as radiance.
// A panel of 0.78 square metres then lights the floor 2.7 m below it with an irradiance of 1.
static const glm::vec3 panelLight = glm::vec3(1.0f, 0.95f, 0.80f) * 9.3f;

// The flashlight: a slightly cool white, to stand out against the warm panels, as intensity (irradiance at 1 m).
// It sits 0.2 m to the right of the eye, so that its shadows show instead of hiding right behind what casts them.
static const glm::vec3 flashlightLight = glm::vec3(0.9f, 0.95f, 1.0f) * 18.0f;
static const float flashlightOffset = 0.2f;              // metres to the right of the eye
static const float flashlightConeDegrees = 26.0f;        // half-angle of the beam's outer edge
static const float flashlightNear = 0.1f, flashlightFar = 30.0f;    // metres: what its shadow map covers

// How much of the glow, the mean of its six levels, is mixed into the picture: a few percent of their sum, as in
// Jimenez 2014
static const float bloomStrength = 0.10f;

// Light that bounces between the walls, floor and ceiling, as irradiance, where all the panels around are on.
// Each cell gets a share of it, from the light grid; the ray-traced light will replace this stand-in.
static const glm::vec3 bounceLight = glm::vec3(0.8f, 0.75f, 0.6f);

// How the G-buffer's vertex shader reads a WorldVertex, as for the chunks' meshes (world/world.cpp), for the vertex
// array and the array buffer bound now
static void SetWorldVertexLayout() {
	const GLsizei stride = sizeof(WorldVertex);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(WorldVertex, position));
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(WorldVertex, normal));
	glEnableVertexAttribArray(2);
	glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(WorldVertex, uv));
	glEnableVertexAttribArray(3);
	glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(WorldVertex, material));
}

// sRGB, as stored in an image, to linear colour, and back
static float FromSrgb(float s) {
	return s <= 0.04045f ? s / 12.92f : std::pow((s + 0.055f) / 1.055f, 2.4f);
}
static float ToSrgb(float c) {
	return c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
}

// The monster's skin: its model's texture, an atlas of flat colours, decoded and scaled to size x size by repeating
// texels (so the colours stay flat), times the model's base colour, and drained to a charcoal grey: a quarter of its
// saturation at a third of its brightness, so the Hollow reads as a shadow with a shape
static Image CreatureSkin(const SkinnedModel &model, int size) {
	Image image = MakeSolid(size, glm::vec3(1.0f));
	int width = 0, height = 0, channels = 0;
	uint8_t *data = model.image.empty() ? NULL
		: stbi_load_from_memory(model.image.data(), (int)model.image.size(), &width, &height, &channels, 4);
	if (data != NULL) {
		for (int y = 0; y < size; ++y) {
			for (int x = 0; x < size; ++x) {
				const uint8_t *from = &data[((size_t)(y * height / size) * width + (x * width / size)) * 4];
				std::copy(from, from + 4, &image.pixels[((size_t)y * size + x) * 4]);
			}
		}
		stbi_image_free(data);
	} else {
		std::cerr << "Warning: the monster's model has no texture that can be read, so it is drawn in one colour" << std::endl;
	}
	for (size_t i = 0; i < image.pixels.size(); i += 4) {
		uint8_t *p = &image.pixels[i];
		glm::vec3 c = glm::vec3(FromSrgb(p[0] / 255.0f), FromSrgb(p[1] / 255.0f), FromSrgb(p[2] / 255.0f)) * glm::vec3(model.baseColour);
		const float luminance = glm::dot(c, glm::vec3(0.2126f, 0.7152f, 0.0722f));
		c = glm::mix(glm::vec3(luminance), c, 0.25f) * 0.35f;
		for (int k = 0; k < 3; ++k) p[k] = (uint8_t)std::lround(ToSrgb(glm::clamp(c[k], 0.0f, 1.0f)) * 255.0f);
	}
	return image;
}

// The props' palette (world/props.h): squares of flat colour, white where no colour is
static Image Palette(int size) {
	Image image = MakeSolid(size, glm::vec3(1.0f));
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			const int paint = (y * paletteRows / size) * paletteColumns + x * paletteColumns / size;
			if (paint >= paintCount) continue;
			const glm::vec3 c = PaintColour((Paint)paint);
			for (int k = 0; k < 3; ++k) image.pixels[((size_t)y * size + x) * 4 + k] = (uint8_t)std::lround(c[k] * 255.0f);
		}
	}
	return image;
}

const char *ViewName(View view) {
	static const char *names[(int)View::count] = { "final", "albedo", "normals", "roughness", "emission", "depth", "ao", "bloom", "shadows", "specular", "gi", "probes", "map", "skeleton" };
	return names[(int)view];
}

Renderer::Renderer(const SkinnedModel &monster)
	: rayPool_(JobPool::DefaultThreads()), specular_(rayPool_, cpuMaterials_), probes_(rayPool_, cpuMaterials_) {
	// The materials, one texture array layer each, in the order of the Material list (world/chunk_mesh.h)
	const int textureSize = 1024;
	std::vector<Image> layers(materialCount);
	layers[Wallpaper] = MakeWallpaper(textureSize);
	layers[Carpet] = LoadImage(PROJECT_DIR "/assets/textures/carpet.jpg", textureSize);
	layers[CeilingTiles] = LoadImage(PROJECT_DIR "/assets/textures/ceiling_tiles.jpg", textureSize);
	layers[PanelDiffuser] = MakePanel(textureSize);
	layers[Concrete] = LoadImage(PROJECT_DIR "/assets/textures/concrete.jpg", textureSize);
	layers[PoolTiles] = MakePoolTiles(textureSize);
	layers[Mirror] = MakeSolid(textureSize, glm::vec3(0.06f, 0.065f, 0.07f));    // dark, so it is a dark gloss without the ray tracer
	layers[WetCarpet] = layers[Carpet];                                          // the carpet under the water
	layers[Water] = MakeSolid(textureSize, glm::vec3(0.55f, 0.70f, 0.72f));
	layers[Glass] = MakeSolid(textureSize, glm::vec3(0.80f, 0.93f, 0.92f));
	layers[Stem] = MakeSolid(textureSize, glm::vec3(0.22f, 0.42f, 0.16f));
	layers[Creature] = CreatureSkin(monster, textureSize);
	layers[Painted] = layers[Glossy] = layers[Glowing] = Palette(textureSize);
	materials_ = CreateTextureArray(layers);
	cpuMaterials_.build(layers);    // the same layers, for the ray tracer (rt/shade.h)

	gBufferProgram_.id = LoadProgram("gbuffer.vert", "gbuffer.frag");
	gBufferProgram_.viewProjection = glGetUniformLocation(gBufferProgram_.id, "viewProjection");
	gBufferProgram_.chunkOffset = glGetUniformLocation(gBufferProgram_.id, "chunkOffset");
	gBufferProgram_.gridCorner = glGetUniformLocation(gBufferProgram_.id, "gridCorner");
	gBufferProgram_.panelLight = glGetUniformLocation(gBufferProgram_.id, "panelLight");
	SetSamplers(gBufferProgram_.id, { "materials", "lightGrid" });

	// The skinned meshes, into the G-buffer through its own fragment shader, and into the flashlight's shadow map
	for (SkinnedProgram *program : { &skinnedProgram_, &skinnedShadowProgram_ }) {
		program->id = program == &skinnedProgram_ ? LoadProgram("skinned.vert", "gbuffer.frag") : LoadProgram("skinned.vert", "shadow.frag");
		program->viewProjection = glGetUniformLocation(program->id, "viewProjection");
		program->model = glGetUniformLocation(program->id, "model");
		program->joints = glGetUniformLocation(program->id, "joints");
		program->meshMaterial = glGetUniformLocation(program->id, "meshMaterial");
		program->gridCorner = glGetUniformLocation(program->id, "gridCorner");
		program->panelLight = glGetUniformLocation(program->id, "panelLight");
	}
	SetSamplers(skinnedProgram_.id, { "materials", "lightGrid" });

	// The moths, all at once (instancing), into the G-buffer
	mothProgram_.id = LoadProgram("instanced.vert", "gbuffer.frag");
	mothProgram_.viewProjection = glGetUniformLocation(mothProgram_.id, "viewProjection");
	mothProgram_.model = mothProgram_.joints = -1;
	mothProgram_.meshMaterial = glGetUniformLocation(mothProgram_.id, "meshMaterial");
	mothProgram_.gridCorner = glGetUniformLocation(mothProgram_.id, "gridCorner");
	mothProgram_.panelLight = glGetUniformLocation(mothProgram_.id, "panelLight");
	SetSamplers(mothProgram_.id, { "materials", "lightGrid" });

	// The skeleton view's lines and dots, from points sent each frame
	skeletonProgram_ = LoadProgram("skeleton.vert", "skeleton.frag");
	skeletonViewProjection_ = glGetUniformLocation(skeletonProgram_, "viewProjection");
	skeletonColour_ = glGetUniformLocation(skeletonProgram_, "colour");
	glGenVertexArrays(1, &skeletonVertexArray_);
	glBindVertexArray(skeletonVertexArray_);
	glGenBuffers(1, &skeletonBuffer_);
	glBindBuffer(GL_ARRAY_BUFFER, skeletonBuffer_);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), (void *)0);
	glBindVertexArray(0);

	specularBlendProgram_.id = LoadProgram("fullscreen.vert", "specular_blend.frag");
	specularBlendProgram_.inverseViewProjection = glGetUniformLocation(specularBlendProgram_.id, "inverseViewProjection");
	specularBlendProgram_.cameraPosition = glGetUniformLocation(specularBlendProgram_.id, "cameraPosition");
	specularBlendProgram_.layerScale = glGetUniformLocation(specularBlendProgram_.id, "layerScale");
	SetSamplers(specularBlendProgram_.id, { "gNormal", "gEmission", "gDepth", "specularLayer" });

	transparentProgram_.id = LoadProgram("gbuffer.vert", "transparent.frag");
	transparentProgram_.viewProjection = glGetUniformLocation(transparentProgram_.id, "viewProjection");
	transparentProgram_.chunkOffset = glGetUniformLocation(transparentProgram_.id, "chunkOffset");
	transparentProgram_.cameraPosition = glGetUniformLocation(transparentProgram_.id, "cameraPosition");
	transparentProgram_.specularDrawn = glGetUniformLocation(transparentProgram_.id, "specularDrawn");
	transparentProgram_.layerScale = glGetUniformLocation(transparentProgram_.id, "layerScale");
	SetSamplers(transparentProgram_.id, { "specularLayer" });

	lightingProgram_.id = LoadProgram("fullscreen.vert", "lighting.frag");
	lightingProgram_.inverseViewProjection = glGetUniformLocation(lightingProgram_.id, "inverseViewProjection");
	lightingProgram_.cameraPosition = glGetUniformLocation(lightingProgram_.id, "cameraPosition");
	lightingProgram_.gridCorner = glGetUniformLocation(lightingProgram_.id, "gridCorner");
	lightingProgram_.panelLight = glGetUniformLocation(lightingProgram_.id, "panelLight");
	lightingProgram_.bounceLight = glGetUniformLocation(lightingProgram_.id, "bounceLight");
	lightingProgram_.flashlightLight = glGetUniformLocation(lightingProgram_.id, "flashlightLight");
	lightingProgram_.flashlightPosition = glGetUniformLocation(lightingProgram_.id, "flashlightPosition");
	lightingProgram_.flashlightDirection = glGetUniformLocation(lightingProgram_.id, "flashlightDirection");
	lightingProgram_.flashlightViewProjection = glGetUniformLocation(lightingProgram_.id, "flashlightViewProjection");
	lightingProgram_.occlusionOn = glGetUniformLocation(lightingProgram_.id, "occlusionOn");
	lightingProgram_.giOn = glGetUniformLocation(lightingProgram_.id, "giOn");
	lightingProgram_.giOnly = glGetUniformLocation(lightingProgram_.id, "giOnly");
	lightingProgram_.probeCorner = glGetUniformLocation(lightingProgram_.id, "probeCorner");
	lightingProgram_.probeSlotOffset = glGetUniformLocation(lightingProgram_.id, "probeSlotOffset");
	SetSamplers(lightingProgram_.id,
		{ "gAlbedo", "gNormal", "gEmission", "gDepth", "lightGrid", "flashlightShadow", "panelShadows", "occlusion", "probeAtlas" });

	probesProgram_.id = LoadProgram("probes.vert", "probes.frag");
	probesProgram_.viewProjection = glGetUniformLocation(probesProgram_.id, "viewProjection");
	probesProgram_.probeCorner = glGetUniformLocation(probesProgram_.id, "probeCorner");
	probesProgram_.probeSlotOffset = glGetUniformLocation(probesProgram_.id, "probeSlotOffset");
	SetSamplers(probesProgram_.id, { "probeAtlas" });

	toneMapProgram_.id = LoadProgram("fullscreen.vert", "tonemap.frag");
	toneMapProgram_.bloomStrength = glGetUniformLocation(toneMapProgram_.id, "bloomStrength");
	SetSamplers(toneMapProgram_.id, { "hdr", "bloom", "logExposure" });

	fxaaProgram_.id = LoadProgram("fullscreen.vert", "fxaa.frag");
	fxaaProgram_.pixel = glGetUniformLocation(fxaaProgram_.id, "pixel");
	fxaaProgram_.frame = glGetUniformLocation(fxaaProgram_.id, "frame");
	fxaaProgram_.brightness = glGetUniformLocation(fxaaProgram_.id, "brightness");
	SetSamplers(fxaaProgram_.id, { "picture" });

	mapProgram_.id = LoadProgram("map.vert", "map.frag");
	mapProgram_.viewProjection = glGetUniformLocation(mapProgram_.id, "viewProjection");
	mapProgram_.chunkOffset = glGetUniformLocation(mapProgram_.id, "chunkOffset");
	mapProgram_.zoneTint = glGetUniformLocation(mapProgram_.id, "zoneTint");
	mapProgram_.chunkShade = glGetUniformLocation(mapProgram_.id, "chunkShade");
	mapProgram_.playerPosition = glGetUniformLocation(mapProgram_.id, "playerPosition");
	SetSamplers(mapProgram_.id, { "materials" });

	debugProgram_.id = LoadProgram("fullscreen.vert", "debug.frag");
	debugProgram_.view = glGetUniformLocation(debugProgram_.id, "view");
	debugProgram_.inverseViewProjection = glGetUniformLocation(debugProgram_.id, "inverseViewProjection");
	debugProgram_.cameraPosition = glGetUniformLocation(debugProgram_.id, "cameraPosition");
	debugProgram_.flashlightDrawn = glGetUniformLocation(debugProgram_.id, "flashlightDrawn");
	debugProgram_.panelSlotsDrawn = glGetUniformLocation(debugProgram_.id, "panelSlotsDrawn");
	debugProgram_.occlusionOn = glGetUniformLocation(debugProgram_.id, "occlusionOn");
	debugProgram_.bloomOn = glGetUniformLocation(debugProgram_.id, "bloomOn");
	debugProgram_.specularDrawn = glGetUniformLocation(debugProgram_.id, "specularDrawn");
	debugProgram_.layerScale = glGetUniformLocation(debugProgram_.id, "layerScale");
	SetSamplers(debugProgram_.id,
		{ "gAlbedo", "gNormal", "gEmission", "gDepth", "flashlightDepth", "panelDepths", "occlusion", "bloom", "specularLayer" });

	// A sampler object's settings replace those of the texture bound to the same unit, while it is bound there
	glGenSamplers(1, &rawDepthSampler_);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_COMPARE_MODE, GL_NONE);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	glGenVertexArrays(1, &emptyVertexArray_);

	// The glass lily: one mesh, drawn wherever one stands
	const PropMesh lily = MakeGlassLily();
	glGenVertexArrays(1, &lilyVertexArray_);
	glBindVertexArray(lilyVertexArray_);
	glGenBuffers(2, lilyBuffers_);
	glBindBuffer(GL_ARRAY_BUFFER, lilyBuffers_[0]);
	glBufferData(GL_ARRAY_BUFFER, lily.mesh.vertices.size() * sizeof(WorldVertex), lily.mesh.vertices.data(), GL_STATIC_DRAW);
	SetWorldVertexLayout();
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, lilyBuffers_[1]);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, lily.mesh.indices.size() * sizeof(uint32_t), lily.mesh.indices.data(), GL_STATIC_DRAW);
	lilyStemIndices_ = (GLsizei)lily.opaqueIndices;
	lilyIndices_ = (GLsizei)lily.mesh.indices.size();

	// The water: its vertices are given each frame
	glGenVertexArrays(1, &waterVertexArray_);
	glBindVertexArray(waterVertexArray_);
	glGenBuffers(1, &waterBuffer_);
	glBindBuffer(GL_ARRAY_BUFFER, waterBuffer_);
	SetWorldVertexLayout();

	// The probes view's ball: a unit sphere of 8 rings of 16 quads, counter-clockwise seen from outside; each point is
	// also its normal
	std::vector<glm::vec3> ball;
	std::vector<uint32_t> ballIndices;
	const int rings = 8, segments = 16;
	for (int r = 0; r <= rings; ++r) {
		const float theta = 3.14159265f * r / rings;
		for (int s = 0; s <= segments; ++s) {
			const float phi = 2.0f * 3.14159265f * s / segments;
			ball.push_back(glm::vec3(std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi)));
		}
	}
	for (int r = 0; r < rings; ++r) {
		for (int s = 0; s < segments; ++s) {
			const uint32_t a = r * (segments + 1) + s, b = a + segments + 1;    // b is below a
			ballIndices.insert(ballIndices.end(), { a, a + 1, b, a + 1, b + 1, b });
		}
	}
	glGenVertexArrays(1, &ballVertexArray_);
	glBindVertexArray(ballVertexArray_);
	glGenBuffers(2, ballBuffers_);
	glBindBuffer(GL_ARRAY_BUFFER, ballBuffers_[0]);
	glBufferData(GL_ARRAY_BUFFER, ball.size() * sizeof(glm::vec3), ball.data(), GL_STATIC_DRAW);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(glm::vec3), (void *)0);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ballBuffers_[1]);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, ballIndices.size() * sizeof(uint32_t), ballIndices.data(), GL_STATIC_DRAW);
	ballIndices_ = (GLsizei)ballIndices.size();
	glBindVertexArray(0);
	glUseProgram(0);

	// The light probes' atlas, filtered bilinearly within each probe's map; 16-bit floats are plenty for irradiance.
	// It starts empty: no probe traced yet.
	probeAtlas_ = CreateTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, ProbeField::atlasWidth, ProbeField::atlasHeight);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, ProbeField::atlasWidth, ProbeField::atlasHeight, GL_RGBA, GL_FLOAT, probes_.atlas());
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

	addSkinnedMesh(monster.vertices, monster.indices);    // monsterMesh

	// The moth's mesh, and a buffer for the moths of each frame, one instance each: attributes 4 and 5 step once per
	// moth rather than once per vertex (glVertexAttribDivisor)
	std::vector<Moths::Vertex> mothVertices;
	std::vector<uint32_t> mothIndices;
	Moths::MakeMesh(mothVertices, mothIndices);
	glGenVertexArrays(1, &mothVertexArray_);
	glBindVertexArray(mothVertexArray_);
	glGenBuffers(3, mothBuffers_);
	glBindBuffer(GL_ARRAY_BUFFER, mothBuffers_[0]);
	glBufferData(GL_ARRAY_BUFFER, mothVertices.size() * sizeof(Moths::Vertex), mothVertices.data(), GL_STATIC_DRAW);
	const GLsizei mothStride = sizeof(Moths::Vertex), instanceStride = sizeof(Moths::Instance);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, mothStride, (void *)offsetof(Moths::Vertex, position));
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, mothStride, (void *)offsetof(Moths::Vertex, normal));
	glEnableVertexAttribArray(2);
	glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, mothStride, (void *)offsetof(Moths::Vertex, uv));
	glEnableVertexAttribArray(3);
	glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, mothStride, (void *)offsetof(Moths::Vertex, wing));
	glBindBuffer(GL_ARRAY_BUFFER, mothBuffers_[2]);
	glEnableVertexAttribArray(4);
	glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, instanceStride, (void *)offsetof(Moths::Instance, place));
	glVertexAttribDivisor(4, 1);
	glEnableVertexAttribArray(5);
	glVertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, instanceStride, (void *)offsetof(Moths::Instance, heading));
	glVertexAttribDivisor(5, 1);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mothBuffers_[1]);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, mothIndices.size() * sizeof(uint32_t), mothIndices.data(), GL_STATIC_DRAW);
	glBindVertexArray(0);
	mothIndices_ = (GLsizei)mothIndices.size();
}

int Renderer::addSkinnedMesh(const std::vector<SkinnedVertex> &vertices, const std::vector<uint32_t> &indices) {
	SkinnedMesh mesh;
	glGenVertexArrays(1, &mesh.vertexArray);
	glBindVertexArray(mesh.vertexArray);
	glGenBuffers(2, mesh.buffers);
	glBindBuffer(GL_ARRAY_BUFFER, mesh.buffers[0]);
	glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(SkinnedVertex), vertices.data(), GL_STATIC_DRAW);
	const GLsizei stride = sizeof(SkinnedVertex);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(SkinnedVertex, position));
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(SkinnedVertex, normal));
	glEnableVertexAttribArray(2);
	glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(SkinnedVertex, uv));
	glEnableVertexAttribArray(3);
	glVertexAttribIPointer(3, 4, GL_UNSIGNED_BYTE, stride, (void *)offsetof(SkinnedVertex, joints));    // as integers
	glEnableVertexAttribArray(4);
	glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(SkinnedVertex, weights));
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, mesh.buffers[1]);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(uint32_t), indices.data(), GL_STATIC_DRAW);
	glBindVertexArray(0);
	mesh.indexCount = (GLsizei)indices.size();
	skinnedMeshes_.push_back(mesh);
	tracedSkins_.emplace_back(vertices, indices);
	return (int)skinnedMeshes_.size() - 1;
}

void Renderer::drawSkinned(const std::vector<SkinnedInstance> &skinned, const SkinnedProgram &program, const glm::mat4 &viewProjection) {
	glUseProgram(program.id);
	glUniformMatrix4fv(program.viewProjection, 1, GL_FALSE, &viewProjection[0][0]);
	for (const SkinnedInstance &instance : skinned) {
		if (instance.skinning.empty()) continue;
		const SkinnedMesh &mesh = skinnedMeshes_[instance.mesh];
		glUniformMatrix4fv(program.model, 1, GL_FALSE, &instance.model[0][0]);
		glUniformMatrix4fv(program.joints, (GLsizei)std::min<size_t>(instance.skinning.size(), 64), GL_FALSE, &instance.skinning[0][0][0]);
		glUniform1f(program.meshMaterial, (float)instance.material);
		glBindVertexArray(mesh.vertexArray);
		glDrawElements(GL_TRIANGLES, mesh.indexCount, GL_UNSIGNED_INT, (void *)0);
	}
	glBindVertexArray(0);
}

Renderer::~Renderer() {
	freeTargets();
	glDeleteVertexArrays(1, &emptyVertexArray_);
	glDeleteVertexArrays(1, &lilyVertexArray_);
	glDeleteBuffers(2, lilyBuffers_);
	glDeleteVertexArrays(1, &waterVertexArray_);
	glDeleteBuffers(1, &waterBuffer_);
	glDeleteVertexArrays(1, &ballVertexArray_);
	glDeleteBuffers(2, ballBuffers_);
	for (SkinnedMesh &mesh : skinnedMeshes_) {
		glDeleteVertexArrays(1, &mesh.vertexArray);
		glDeleteBuffers(2, mesh.buffers);
	}
	glDeleteSamplers(1, &rawDepthSampler_);
	glDeleteTextures(1, &materials_);
	glDeleteTextures(1, &probeAtlas_);
	glDeleteProgram(gBufferProgram_.id);
	glDeleteProgram(skinnedProgram_.id);
	glDeleteProgram(skinnedShadowProgram_.id);
	glDeleteProgram(mothProgram_.id);
	glDeleteProgram(skeletonProgram_);
	glDeleteVertexArrays(1, &skeletonVertexArray_);
	glDeleteBuffers(1, &skeletonBuffer_);
	glDeleteVertexArrays(1, &mothVertexArray_);
	glDeleteBuffers(3, mothBuffers_);
	glDeleteProgram(lightingProgram_.id);
	glDeleteProgram(specularBlendProgram_.id);
	glDeleteProgram(transparentProgram_.id);
	glDeleteProgram(probesProgram_.id);
	glDeleteProgram(toneMapProgram_.id);
	glDeleteProgram(fxaaProgram_.id);
	glDeleteProgram(mapProgram_.id);
	glDeleteProgram(debugProgram_.id);
}

void Renderer::freeTargets() {
	glDeleteFramebuffers(1, &gBuffer_);
	glDeleteFramebuffers(1, &hdrBuffer_);
	glDeleteFramebuffers(1, &transparentBuffer_);
	glDeleteFramebuffers(1, &ldrBuffer_);
	const GLuint textures[] = { gAlbedo_, gNormal_, gEmission_, gDepth_, hdrColour_, ldrColour_ };
	glDeleteTextures(6, textures);
	gBuffer_ = hdrBuffer_ = transparentBuffer_ = ldrBuffer_ = gAlbedo_ = gNormal_ = gEmission_ = gDepth_ = hdrColour_ = ldrColour_ = 0;
}

void Renderer::resize(int width, int height) {
	freeTargets();
	width_ = width;
	height_ = height;

	// Albedo in sRGB keeps its precision in the darks; normals and emitted light need more than 8 bits
	gAlbedo_ = CreateTarget(GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, width, height);
	gNormal_ = CreateTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, width, height);
	gEmission_ = CreateTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, width, height);
	gDepth_ = CreateTarget(GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, width, height);
	glGenFramebuffers(1, &gBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, gBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gAlbedo_, 0);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, gNormal_, 0);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, gEmission_, 0);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, gDepth_, 0);
	const GLenum buffers[3] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2 };
	glDrawBuffers(3, buffers);
	CheckComplete("G-buffer");

	hdrColour_ = CreateTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, width, height);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);    // the bloom's filters rely on bilinear filtering
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glGenFramebuffers(1, &hdrBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, hdrBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrColour_, 0);
	CheckComplete("HDR");
	glGenFramebuffers(1, &transparentBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, transparentBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrColour_, 0);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, gDepth_, 0);
	CheckComplete("see-through surfaces");

	// 8 bits are enough after tone mapping and gamma, as on the screen; FXAA reads it with bilinear filtering
	ldrColour_ = CreateTarget(GL_RGBA8, GL_RGBA, GL_UNSIGNED_BYTE, width, height);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glGenFramebuffers(1, &ldrBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, ldrBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ldrColour_, 0);
	CheckComplete("LDR");
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::render(const World &world, const Camera &camera, float time, const RenderSettings &settings, const Life &life,
	GLuint target, int width, int height) {
	const std::vector<SkinnedInstance> &skinned = life.skinned;
	if (width != width_ || height != height_) resize(width, height);
	const glm::mat4 projection = camera.projectionMatrix((float)width / height);
	const glm::mat4 viewProjection = projection * camera.viewMatrix();

	// The panels around the camera, as they shine now, with the shadow maps of the nearest ones
	timers_.begin(GpuTimers::Shadows);
	if (settings.shadows) shadows_.updatePanels(world, camera.position);
	lightGrid_.update(world, settings.shadows ? &shadows_ : NULL, camera.position, time, life.eaterPosition, life.eaterReach);
	const glm::ivec2 gridCorner = lightGrid_.corner();

	// The flashlight, and its shadow map, seen from the light looking where the camera looks
	const glm::vec3 forward = camera.forward(), right = camera.right();
	const glm::vec3 flashlightPosition = camera.position + right * flashlightOffset;
	const glm::mat4 flashlightViewProjection =
		glm::perspective(glm::radians(2.0f * flashlightConeDegrees + 4.0f), 1.0f, flashlightNear, flashlightFar)
		* glm::lookAt(flashlightPosition, flashlightPosition + forward, glm::cross(right, forward));
	if (settings.flashlight && settings.shadows) {
		shadows_.drawFlashlight(world, flashlightViewProjection, [&] { drawSkinned(skinned, skinnedShadowProgram_, flashlightViewProjection); });
	} else if (settings.flashlight) {
		shadows_.clearFlashlight();
	}
	timers_.end();

	// The ray tracer's snapshot of the maze around the camera: the light grid's cells, and the lights and the camera
	// as the GPU has them this frame
	const glm::mat4 inverseViewProjection = glm::inverse(viewProjection);
	const glm::vec3 flashlight = settings.flashlight ? flashlightLight : glm::vec3(0.0f);
	Scene &scene = specular_.scene();
	const ChunkCoord origin = world.origin();
	scene.build(gridCorner, [&](glm::ivec2 chunk) { return world.layoutAt(ChunkCoord{ origin.x + chunk.x, origin.z + chunk.y }); },
		lightGrid_.texels());
	std::vector<std::shared_ptr<const TracedMesh>> posed;
	for (const SkinnedInstance &s : skinned) posed.push_back(tracedSkins_[s.mesh].pose(s.model, s.skinning, s.material));
	scene.setCreatures(posed);
	scene.panelLight = panelLight;
	scene.bounceLight = bounceLight;
	scene.flashlightLight = flashlight;
	scene.flashlightPosition = flashlightPosition;
	scene.flashlightDirection = forward;
	scene.cameraPosition = camera.position;
	scene.viewProjection = viewProjection;
	scene.inverseViewProjection = inverseViewProjection;
	scene.originCell = glm::i64vec2(origin.x, origin.z) * (int64_t)chunkCells;
	scene.probes = settings.gi ? &probes_ : NULL;

	// The light probes: the batch traced since the last frame is taken in and the next one begins, in the background,
	// and the rows of the atlas that changed go to the GPU. Before the specular layer begins, as its rays read the
	// probes too.
	if (settings.gi) {
		probes_.update(scene, world.seed());
		int first, last;
		probes_.takeChangedRows(first, last);
		if (last > first) {
			glBindTexture(GL_TEXTURE_2D, probeAtlas_);
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, first, ProbeField::atlasWidth, last - first, GL_RGBA, GL_FLOAT,
				probes_.atlas() + (size_t)first * ProbeField::atlasWidth);
		}
	}

	// The specular layer is traced on the CPU's worker threads while the GPU draws the G-buffer and lights it; the view
	// of the bounced light alone has none
	const bool giOnly = settings.view == View::Gi;
	if (settings.rayTracing && !giOnly) specular_.begin(width, height);

	// 1. The G-buffer
	timers_.begin(GpuTimers::GBuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, gBuffer_);
	glViewport(0, 0, width, height);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glEnable(GL_FRAMEBUFFER_SRGB);    // the albedo target is sRGB: colours written to it are encoded, and decoded when read
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glUseProgram(gBufferProgram_.id);
	glUniformMatrix4fv(gBufferProgram_.viewProjection, 1, GL_FALSE, &viewProjection[0][0]);
	glUniform2iv(gBufferProgram_.gridCorner, 1, &gridCorner[0]);
	glUniform3fv(gBufferProgram_.panelLight, 1, &panelLight[0]);
	BindTexture(0, GL_TEXTURE_2D_ARRAY, materials_);
	BindTexture(1, GL_TEXTURE_2D, lightGrid_.texture());
	world.draw(viewProjection, gBufferProgram_.chunkOffset, -1, -1);
	// The lilies' stems, wherever the snapshot has a lily; their glass comes after the lighting (the other props are
	// in the chunks' meshes)
	glBindVertexArray(lilyVertexArray_);
	for (const SceneProp &prop : scene.props) {
		if (prop.kind != PropKind::GlassLily) continue;
		glUniform3fv(gBufferProgram_.chunkOffset, 1, &prop.position[0]);
		glDrawElements(GL_TRIANGLES, lilyStemIndices_, GL_UNSIGNED_INT, (void *)0);
	}
	// The creatures
	if (!skinned.empty()) {
		glUseProgram(skinnedProgram_.id);
		glUniform2iv(skinnedProgram_.gridCorner, 1, &gridCorner[0]);
		glUniform3fv(skinnedProgram_.panelLight, 1, &panelLight[0]);
		drawSkinned(skinned, skinnedProgram_, viewProjection);
	}
	// The moths, in one draw
	if (!life.moths.empty()) {
		glUseProgram(mothProgram_.id);
		glUniformMatrix4fv(mothProgram_.viewProjection, 1, GL_FALSE, &viewProjection[0][0]);
		glUniform1f(mothProgram_.meshMaterial, (float)Painted);
		glUniform2iv(mothProgram_.gridCorner, 1, &gridCorner[0]);
		glUniform3fv(mothProgram_.panelLight, 1, &panelLight[0]);
		glBindBuffer(GL_ARRAY_BUFFER, mothBuffers_[2]);
		glBufferData(GL_ARRAY_BUFFER, life.moths.size() * sizeof(Moths::Instance), life.moths.data(), GL_STREAM_DRAW);
		glBindVertexArray(mothVertexArray_);
		glDrawElementsInstanced(GL_TRIANGLES, mothIndices_, GL_UNSIGNED_INT, (void *)0, (GLsizei)life.moths.size());
		glBindVertexArray(0);
	}
	glDisable(GL_FRAMEBUFFER_SRGB);
	timers_.end();

	// 2. Ambient occlusion, at half resolution
	glBindVertexArray(emptyVertexArray_);
	if (settings.occlusion != Occlusion::Off) {
		timers_.begin(GpuTimers::AmbientOcclusion);
		ambientOcclusion_.draw(settings.occlusion, gDepth_, gNormal_, projection, viewProjection, camera.position, width, height);
		timers_.end();
	}

	// 3. Lighting: one triangle over the whole screen, into the HDR target
	timers_.begin(GpuTimers::Lighting);
	glBindFramebuffer(GL_FRAMEBUFFER, hdrBuffer_);
	glViewport(0, 0, width, height);
	glDisable(GL_DEPTH_TEST);
	glUseProgram(lightingProgram_.id);
	glUniformMatrix4fv(lightingProgram_.inverseViewProjection, 1, GL_FALSE, &inverseViewProjection[0][0]);
	glUniform3fv(lightingProgram_.cameraPosition, 1, &camera.position[0]);
	glUniform2iv(lightingProgram_.gridCorner, 1, &gridCorner[0]);
	glUniform3fv(lightingProgram_.panelLight, 1, &panelLight[0]);
	glUniform3fv(lightingProgram_.bounceLight, 1, &bounceLight[0]);
	glUniform3fv(lightingProgram_.flashlightLight, 1, &flashlight[0]);
	glUniform3fv(lightingProgram_.flashlightPosition, 1, &flashlightPosition[0]);
	glUniform3fv(lightingProgram_.flashlightDirection, 1, &forward[0]);
	glUniformMatrix4fv(lightingProgram_.flashlightViewProjection, 1, GL_FALSE, &flashlightViewProjection[0][0]);
	BindTexture(0, GL_TEXTURE_2D, gAlbedo_);
	BindTexture(1, GL_TEXTURE_2D, gNormal_);
	BindTexture(2, GL_TEXTURE_2D, gEmission_);
	BindTexture(3, GL_TEXTURE_2D, gDepth_);
	BindTexture(4, GL_TEXTURE_2D, lightGrid_.texture());
	BindTexture(5, GL_TEXTURE_2D, shadows_.flashlightMap());
	BindTexture(6, GL_TEXTURE_2D_ARRAY, shadows_.panelMaps());
	BindTexture(7, GL_TEXTURE_2D, ambientOcclusion_.texture());
	glUniform1i(lightingProgram_.occlusionOn, settings.occlusion != Occlusion::Off ? 1 : 0);
	// The probes' grid counted from the origin chunk's corner, as the shader counts cells, and where that corner's
	// cell sits in the grid, which wraps around every 32 cells
	const glm::ivec2 probeCorner = glm::ivec2(probes_.corner() - scene.originCell);
	const glm::ivec2 probeSlotOffset((int)(scene.originCell.x & (ProbeField::size - 1)), (int)(scene.originCell.y & (ProbeField::size - 1)));
	glUniform1i(lightingProgram_.giOn, settings.gi ? 1 : 0);
	glUniform1i(lightingProgram_.giOnly, giOnly ? 1 : 0);
	glUniform2iv(lightingProgram_.probeCorner, 1, &probeCorner[0]);
	glUniform2iv(lightingProgram_.probeSlotOffset, 1, &probeSlotOffset[0]);
	BindTexture(8, GL_TEXTURE_2D, probeAtlas_);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	timers_.end();

	// The specular layer over the mirrors and wet floors, once the CPU has finished it
	timers_.begin(GpuTimers::Specular);
	const bool specularDrawn = settings.rayTracing && !giOnly && specular_.finish();
	if (specularDrawn) {
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		glUseProgram(specularBlendProgram_.id);
		glUniformMatrix4fv(specularBlendProgram_.inverseViewProjection, 1, GL_FALSE, &inverseViewProjection[0][0]);
		glUniform3fv(specularBlendProgram_.cameraPosition, 1, &camera.position[0]);
		glUniform1f(specularBlendProgram_.layerScale, (float)specular_.scale());
		BindTexture(0, GL_TEXTURE_2D, gNormal_);
		BindTexture(1, GL_TEXTURE_2D, gEmission_);
		BindTexture(2, GL_TEXTURE_2D, gDepth_);
		BindTexture(3, GL_TEXTURE_2D, specular_.texture());
		glDrawArrays(GL_TRIANGLES, 0, 3);
		glDisable(GL_BLEND);
	}

	// The see-through surfaces over the picture, behind what the G-buffer holds in front of them: the water over each
	// cell of a pool near the camera (seen from below too, so from both sides), and the lilies' glass
	water_.clear();
	for (int z = 0; z < Scene::size; ++z) {
		for (int x = 0; x < Scene::size; ++x) {
			if (!(scene.cells[z * Scene::size + x].flags & CellBits::pool)) continue;
			const glm::vec2 lo = glm::vec2(scene.corner + glm::ivec2(x, z)) * cellSize, hi = lo + cellSize;
			const glm::vec2 corners[6] = { lo, glm::vec2(lo.x, hi.y), hi, lo, hi, glm::vec2(hi.x, lo.y) };    // counter-clockwise from above
			for (const glm::vec2 &c : corners) water_.push_back({ glm::vec3(c.x, waterLevel, c.y), glm::vec3(0.0f, 1.0f, 0.0f), glm::vec2(0.0f), (float)Water });
		}
	}
	if (!giOnly && (!water_.empty() || !scene.props.empty())) {
		glBindFramebuffer(GL_FRAMEBUFFER, transparentBuffer_);
		glEnable(GL_DEPTH_TEST);
		glDepthMask(GL_FALSE);
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_SRC1_COLOR);
		glUseProgram(transparentProgram_.id);
		glUniformMatrix4fv(transparentProgram_.viewProjection, 1, GL_FALSE, &viewProjection[0][0]);
		glUniform3fv(transparentProgram_.cameraPosition, 1, &camera.position[0]);
		glUniform1i(transparentProgram_.specularDrawn, specularDrawn ? 1 : 0);
		glUniform1f(transparentProgram_.layerScale, (float)specular_.scale());
		BindTexture(0, GL_TEXTURE_2D, specular_.texture());
		if (!water_.empty()) {
			glDisable(GL_CULL_FACE);
			glUniform3f(transparentProgram_.chunkOffset, 0.0f, 0.0f, 0.0f);
			glBindVertexArray(waterVertexArray_);
			glBindBuffer(GL_ARRAY_BUFFER, waterBuffer_);
			glBufferData(GL_ARRAY_BUFFER, water_.size() * sizeof(WorldVertex), water_.data(), GL_STREAM_DRAW);
			glDrawArrays(GL_TRIANGLES, 0, (GLsizei)water_.size());
			glEnable(GL_CULL_FACE);
		}
		glBindVertexArray(lilyVertexArray_);
		for (const SceneProp &prop : scene.props) {
			if (prop.kind != PropKind::GlassLily) continue;
			glUniform3fv(transparentProgram_.chunkOffset, 1, &prop.position[0]);
			glDrawElements(GL_TRIANGLES, lilyIndices_ - lilyStemIndices_, GL_UNSIGNED_INT, (void *)(lilyStemIndices_ * sizeof(uint32_t)));
		}
		glBindVertexArray(emptyVertexArray_);
		glDepthMask(GL_TRUE);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_BLEND);
	}

	// The probes view: each light probe traced so far as a little ball where it floats, behind what the G-buffer holds
	// in front of it, showing the light its map holds for each direction
	if (settings.view == View::Probes && settings.gi) {
		glBindFramebuffer(GL_FRAMEBUFFER, transparentBuffer_);
		glEnable(GL_DEPTH_TEST);
		glUseProgram(probesProgram_.id);
		glUniformMatrix4fv(probesProgram_.viewProjection, 1, GL_FALSE, &viewProjection[0][0]);
		glUniform2iv(probesProgram_.probeCorner, 1, &probeCorner[0]);
		glUniform2iv(probesProgram_.probeSlotOffset, 1, &probeSlotOffset[0]);
		BindTexture(0, GL_TEXTURE_2D, probeAtlas_);
		glBindVertexArray(ballVertexArray_);
		glDrawElementsInstanced(GL_TRIANGLES, ballIndices_, GL_UNSIGNED_INT, (void *)0, ProbeField::count);
		glBindVertexArray(emptyVertexArray_);
		glDisable(GL_DEPTH_TEST);
	}
	timers_.end();

	// 4. Bloom
	if (settings.bloom) {
		timers_.begin(GpuTimers::Bloom);
		bloom_.draw(hdrColour_, width, height);
		timers_.end();
	}

	// 5. Tone mapping, after measuring the picture for the exposure
	timers_.begin(GpuTimers::ToneMapping);
	autoExposure_.update(hdrColour_, width, height, time - lastTime_);
	lastTime_ = time;
	glBindFramebuffer(GL_FRAMEBUFFER, ldrBuffer_);
	glViewport(0, 0, width, height);
	glUseProgram(toneMapProgram_.id);
	glUniform1f(toneMapProgram_.bloomStrength, settings.bloom ? bloomStrength : 0.0f);
	BindTexture(0, GL_TEXTURE_2D, hdrColour_);
	BindTexture(1, GL_TEXTURE_2D, bloom_.texture());
	BindTexture(2, GL_TEXTURE_2D, autoExposure_.texture());
	glDrawArrays(GL_TRIANGLES, 0, 3);
	timers_.end();

	// 6. FXAA and grain, into the target
	timers_.begin(GpuTimers::Fxaa);
	glBindFramebuffer(GL_FRAMEBUFFER, target);
	glUseProgram(fxaaProgram_.id);
	glUniform2f(fxaaProgram_.pixel, 1.0f / width, 1.0f / height);
	glUniform1ui(fxaaProgram_.frame, frame_++);
	glUniform1f(fxaaProgram_.brightness, settings.brightness);
	BindTexture(0, GL_TEXTURE_2D, ldrColour_);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	timers_.end();
	timers_.endFrame();

	// 7. A debug view, over the picture (the bounced light and the probes have been drawn as the picture)
	if (settings.view != View::Final && settings.view != View::Gi && settings.view != View::Probes && settings.view != View::Skeleton) {
		glUseProgram(debugProgram_.id);
		glUniform1i(debugProgram_.view, (GLint)settings.view);
		glUniformMatrix4fv(debugProgram_.inverseViewProjection, 1, GL_FALSE, &inverseViewProjection[0][0]);
		glUniform3fv(debugProgram_.cameraPosition, 1, &camera.position[0]);
		glUniform1i(debugProgram_.flashlightDrawn, settings.flashlight ? 1 : 0);
		glUniform1i(debugProgram_.panelSlotsDrawn, (GLint)shadows_.drawnSlots());
		glUniform1i(debugProgram_.occlusionOn, settings.occlusion != Occlusion::Off ? 1 : 0);
		glUniform1i(debugProgram_.bloomOn, settings.bloom ? 1 : 0);
		glUniform1i(debugProgram_.specularDrawn, specularDrawn ? 1 : 0);
		glUniform1f(debugProgram_.layerScale, (float)specular_.scale());
		BindTexture(8, GL_TEXTURE_2D, specular_.texture());
		BindTexture(0, GL_TEXTURE_2D, gAlbedo_);
		BindTexture(1, GL_TEXTURE_2D, gNormal_);
		BindTexture(2, GL_TEXTURE_2D, gEmission_);
		BindTexture(3, GL_TEXTURE_2D, gDepth_);
		BindTexture(4, GL_TEXTURE_2D, shadows_.flashlightMap());
		BindTexture(5, GL_TEXTURE_2D_ARRAY, shadows_.panelMaps());
		BindTexture(6, GL_TEXTURE_2D, ambientOcclusion_.texture());
		BindTexture(7, GL_TEXTURE_2D, bloom_.texture());
		glBindSampler(4, rawDepthSampler_);
		glBindSampler(5, rawDepthSampler_);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		glBindSampler(4, 0);
		glBindSampler(5, 0);
	}

	// 8. The skeleton view: the creatures' bones over the picture, seen through whatever is in front of them
	if (settings.view == View::Skeleton && !life.bones.empty()) {
		glUseProgram(skeletonProgram_);
		glUniformMatrix4fv(skeletonViewProjection_, 1, GL_FALSE, &viewProjection[0][0]);
		glBindVertexArray(skeletonVertexArray_);
		glBindBuffer(GL_ARRAY_BUFFER, skeletonBuffer_);
		glBufferData(GL_ARRAY_BUFFER, life.bones.size() * sizeof(glm::vec3), life.bones.data(), GL_STREAM_DRAW);
		glUniform3f(skeletonColour_, 0.2f, 1.0f, 0.3f);
		glDrawArrays(GL_LINES, 0, (GLsizei)life.bones.size());
		glEnable(GL_PROGRAM_POINT_SIZE);
		glUniform3f(skeletonColour_, 1.0f, 0.85f, 0.1f);
		glDrawArrays(GL_POINTS, 0, (GLsizei)life.bones.size());
		glDisable(GL_PROGRAM_POINT_SIZE);
	}

	glBindVertexArray(0);
	glEnable(GL_DEPTH_TEST);
}

void Renderer::readHdr(std::vector<glm::vec3> &pixels) const {
	pixels.resize((size_t)width_ * height_);
	GLint previous = 0;
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, hdrBuffer_);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, width_, height_, GL_RGB, GL_FLOAT, pixels.data());
	glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous);
}

void Renderer::renderMap(const World &world, const Camera &camera, GLuint target, int width, int height) {
	glBindFramebuffer(GL_FRAMEBUFFER, target);
	glViewport(0, 0, width, height);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glClearColor(0.513f, 0.470f, 0.326f, 1.0f);    // the haze of the lit view, gamma-encoded
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	// Straight down from 100 m above the player, without perspective, north (-z) at the top:
	// 280 m from top to bottom, so all 7 x 7 chunks that can be loaded fit in
	const float aspect = (float)width / height;
	const glm::vec3 above = camera.position + glm::vec3(0.0f, 100.0f, 0.0f);
	const glm::mat4 view = glm::lookAt(above, camera.position, glm::vec3(0.0f, 0.0f, -1.0f));
	const glm::mat4 viewProjection = glm::ortho(-140.0f * aspect, 140.0f * aspect, -140.0f, 140.0f, 1.0f, 200.0f) * view;

	glUseProgram(mapProgram_.id);
	glUniformMatrix4fv(mapProgram_.viewProjection, 1, GL_FALSE, &viewProjection[0][0]);
	glUniform3fv(mapProgram_.playerPosition, 1, &camera.position[0]);
	BindTexture(0, GL_TEXTURE_2D_ARRAY, materials_);
	world.draw(viewProjection, mapProgram_.chunkOffset, mapProgram_.zoneTint, mapProgram_.chunkShade);
}
