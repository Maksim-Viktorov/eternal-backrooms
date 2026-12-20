#pragma once

#include <render/texture.h>
#include <rt/job_pool.h>
#include <rt/scene.h>
#include <rt/shade.h>

#include <glm/glm.hpp>

#include <vector>

// The ray tracer's part of each frame, on the CPU's worker threads: what mirrors, glass, water and wet floors show
// (the specular layer, to come), traced in a snapshot of the maze around the camera that the renderer takes each frame
class Specular {
public:
	Specular();    // starts the worker threads

	// The CPU's copy of the materials' textures: the same layers as the GPU's (see render/renderer.cpp)
	void loadMaterials(const std::vector<Image> &layers);

	// This frame's snapshot: the renderer fills it in once the light grid is, with the lights and the camera
	Scene &scene() { return scene_; }

	// Every pixel of a width x height picture from the snapshot's camera, traced and shaded on the CPU as the
	// lighting pass draws it, haze included: for comparing the two (--rt-compare). Rows from the bottom, as OpenGL's.
	void renderDirect(int width, int height, std::vector<glm::vec3> &pixels);

private:
	JobPool pool_;
	MaterialTextures textures_;
	Scene scene_;
};
