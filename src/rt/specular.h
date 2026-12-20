#pragma once

#include <render/texture.h>
#include <rt/job_pool.h>
#include <rt/scene.h>
#include <rt/shade.h>

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <vector>

// The specular layer: what mirrors, glass, water and wet floors show, ray traced on the CPU's worker threads each
// frame while the GPU draws the rest, in a snapshot of the maze around the camera that the renderer takes.
//
// The layer is half as wide and as high as the picture, at scale 2: texel (i, j) is what pixel (2i, 2j) shows. Only
// the tiles of 16 x 16 texels where something specular can show are traced; if they would take longer than the frame
// allows, the texels get coarser, up to scale 4, until there is time again.
//
// From each texel a ray goes from the camera; where it meets a specular surface, the rays that surface sends on are
// followed (Whitted 1980), for 4 surfaces in a row (6 inside glass or water): reflected off mirrors, and reflected and
// refracted at glass and water, each by its share from Fresnel's equations (in Schlick's approximation), with total
// internal reflection, and absorbed on the way through glass and water (Beer and Lambert). Wherever the rays end, the
// surface is shaded as the GPU shades it (rt/shade.h).
//
// Each texel holds a colour, and in alpha its class times 1000 plus the distance from the camera to the surface,
// for shaders/specular_blend.frag, which lays it over the picture.
class Specular {
public:
	// What a texel of the layer shows, as shaders/specular_blend.frag reads it
	enum Class { Nothing = 0, MirrorClass = 1, GlassClass = 2, WaterClass = 3, WetClass = 4 };

	Specular();     // starts the worker threads; needs an OpenGL context, for the layer's texture
	~Specular();
	Specular(const Specular &) = delete;
	Specular &operator=(const Specular &) = delete;

	// The CPU's copy of the materials' textures: the same layers as the GPU's (see render/renderer.cpp)
	void loadMaterials(const std::vector<Image> &layers);

	// This frame's snapshot: the renderer fills it in once the light grid is, with the lights and the camera
	Scene &scene() { return scene_; }

	// Start tracing this frame's layer, for a width x height picture, from the snapshot as it is now. The snapshot
	// must not change until finish().
	void begin(int width, int height);
	// Wait until this frame's layer is traced, helping with it meanwhile, and upload it. False if nothing specular
	// can be seen, so that there is nothing to lay over the picture.
	bool finish();

	GLuint texture() const { return texture_; }
	int scale() const { return scale_; }    // pixels of the picture along each side of a texel of the layer

	// For the last frame finished: how long the layer took on the CPU, from begin() until its last tile was done,
	// how long finish() waited for it, and how many rays (shadow rays too) were traced
	float layerMs() const { return layerMs_; }
	float waitMs() const { return waitMs_; }
	uint64_t rays() const { return rays_; }

	// Every pixel of a width x height picture from the snapshot's camera, traced and shaded on the CPU as the
	// lighting pass draws it, haze included: for comparing the two (--rt-compare). Rows from the bottom, as OpenGL's.
	void renderDirect(int width, int height, std::vector<glm::vec3> &pixels);

private:
	enum class Medium { Air, Glass, Water };

	glm::vec3 pixelDirection(float x, float y, int width, int height) const;
	void resize(int width, int height, int scale);
	void findRects();
	int markTiles(int scale, std::vector<uint8_t> &tiles) const;
	void traceTile(int tile);
	glm::vec3 incoming(const Ray &ray, float travelled, float weight, int bounces, Medium medium) const;
	glm::vec3 outgoing(const Hit &hit, glm::vec3 direction, float travelled, float weight, int bounces, Medium medium) const;
	glm::vec3 dielectric(const Hit &hit, glm::vec3 direction, float travelled, float weight, int bounces, Medium medium) const;

	JobPool pool_;
	MaterialTextures textures_;
	Scene scene_;

	int width_ = 0, height_ = 0;        // of the picture
	int scale_ = 2;                     // pixels along each side of a texel
	int layerWidth_ = 0, layerHeight_ = 0, tilesX_ = 0, tilesY_ = 0;
	std::vector<glm::vec4> rects_;      // of the screen where something specular can show, this frame
	std::vector<uint8_t> tiles_;        // marked at a scale being tried
	int fittingScale_ = 2;              // the finest within the budget in the last frame
	float raysPerTexel_ = 1.0f;         // in the last frame traced
	int lateSteps_ = 0, onTimeFrames_ = 0;    // how much coarser the layer is for having been late, and since when
	float coneAngle_ = 0.0f;            // how wide a texel looks from the camera, in radians
	std::vector<glm::vec4> layer_;
	std::vector<uint8_t> traced_, tracedBefore_;    // for each tile: traced this frame, and in the last
	bool tracing_ = false;
	JobPool::Batch batch_;
	GLuint texture_ = 0;

	std::chrono::steady_clock::time_point begun_;
	std::atomic<int64_t> lastDone_{ 0 };     // when the last tile was done, in steady_clock ticks
	std::atomic<uint64_t> raysNow_{ 0 };
	std::atomic<int> texelsDone_{ 0 };      // in the tiles traced, not left for being late
	std::atomic<bool> late_{ false };
	float layerMs_ = 0.0f, waitMs_ = 0.0f;
	uint64_t rays_ = 0;
};
