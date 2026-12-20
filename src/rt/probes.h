#pragma once

#include <rt/job_pool.h>
#include <rt/scene.h>
#include <rt/shade.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cstdint>
#include <vector>

// The octahedral map: a direction folded onto the square [-1, 1] x [-1, 1] and back (Cigolle et al. 2014), as
// shaders/gbuffer.frag stores normals: the half of the sphere towards +z is the diamond in the middle, and the other
// half is folded out over the four corners
glm::vec2 OctahedralEncode(glm::vec3 direction);
glm::vec3 OctahedralDecode(glm::vec2 point);

// The light probes: the light that bounces between the walls, floor and ceiling, ray traced on the CPU in the
// background and read by shaders/lighting.frag for every pixel. This is dynamic diffuse global illumination (DDGI,
// Majercik et al. 2019), with the maze's wall map in place of its visibility tests: walls stand on cell edges, so a
// pixel only takes light from the probes of cells that no wall cuts off from its own.
//
// A probe floats in the middle of each of the 32 x 32 cells around the camera, at 0.6 m and at 2.0 m: 2,048 in all.
// Each holds the irradiance arriving from every direction, that is how much light a surface facing that way would
// receive from the surfaces around it. To update a probe, 64 rays leave it in a spiral that covers the sphere evenly
// (spherical Fibonacci), turned at random each time, and each brings back the light of the surface it meets: lit by
// the panels near it that nothing hides, and by the probes' own light from earlier updates, so that the light
// bounces once more with every update. Each direction's irradiance is the rays' light weighted by the cosine of
// their angle to it, a Monte Carlo estimate, and is mixed into what the probe held before (hysteresis), which
// averages away the noise of so few rays.
//
// A probe keeps its irradiance in a map of 6 x 6 directions, the sphere folded flat (an octahedral map, Cigolle et
// al. 2014), with a border of one texel copied from across the map's edges, so that bilinear filtering reads smoothly
// over them. The maps of all the probes sit side by side in one atlas, which the GPU reads as a texture. The cells
// wrap around the atlas (cell x lands in column x mod 32), so as the camera moves on, only the cells that come into
// the grid need new probes.
class ProbeField {
public:
	static constexpr int size = 32;                // cells along x and along z
	static constexpr int levels = 2;               // probes in each cell, one above the other
	static constexpr int count = size * size * levels;
	static constexpr int interior = 6;             // directions along each side of a probe's map
	static constexpr int mapSize = interior + 2;   // texels along each side, with the border
	static constexpr int atlasWidth = size * mapSize, atlasHeight = size * levels * mapSize;
	static constexpr int rays = 64;                // per update of a probe
	static constexpr int batchSize = 256;          // probes updated together, all from one band of rows of the atlas

	// How high the probes of each level float above the floor, in metres
	static float height(int level) { return level == 0 ? 0.6f : 2.0f; }

	// Traces on `pool`'s worker threads and shades with `textures`, which must outlive it
	ProbeField(JobPool &pool, const MaterialTextures &textures);
	~ProbeField();    // waits for the probes being traced
	ProbeField(const ProbeField &) = delete;
	ProbeField &operator=(const ProbeField &) = delete;

	// Once a frame, from the main thread, while no ray is being traced in the probes' light (that is, not between
	// Specular::begin and finish). If the batch of probes started earlier is done, its new light is taken in; then
	// the grid follows the camera, and the next batch starts tracing in the background, in a copy of `scene`.
	// A new maze (`seed`) starts every probe afresh.
	void update(const Scene &scene, uint64_t seed);
	// Wait until the batch being traced is done (for tests, which want every batch finished)
	void wait();

	// The atlas, row by row from the bottom, as OpenGL takes it: each texel's irradiance, and in alpha 1 where its
	// probe has been traced, 0 where it has not yet
	const glm::vec4 *atlas() const { return atlas_.data(); }
	// The rows of the atlas that changed since the last call, from `first` up to `last` (left out); none if equal
	void takeChangedRows(int &first, int &last);

	// The cell in the grid's corner, counted from the corner of chunk (0, 0), as Scene::originCell counts cells
	glm::i64vec2 corner() const { return corner_; }
	bool inGrid(glm::i64vec2 cell) const {
		return cell.x >= corner_.x && cell.y >= corner_.y && cell.x < corner_.x + size && cell.y < corner_.y + size;
	}

	// A probe's irradiance from direction N, read from its map as the GPU reads it (bilinearly), and in alpha whether
	// it has been traced. `cell` is counted as corner() counts it and must be in the grid.
	glm::vec4 sample(glm::i64vec2 cell, int level, glm::vec3 N) const;

	// How many probe updates have been taken in so far, and the rays they traced, shadow rays too
	uint64_t updates() const { return updates_; }
	uint64_t raysTraced() const { return rays_; }

private:
	struct Result {
		bool traced = false;
		uint64_t raysTraced = 0;
		glm::vec3 irradiance[interior * interior];
	};

	void traceProbe(int index, Result &result) const;
	glm::vec3 incoming(glm::vec3 origin, glm::vec3 direction) const;
	void takeResults();
	void follow(glm::i64vec2 centre);    // move the grid to be centred on a cell
	void store(int index, const glm::vec3 *irradiance);    // a probe's map into the atlas, its border too
	void forget(int index);              // mark a probe as not traced
	void changed(int index);

	JobPool &pool_;
	const MaterialTextures &textures_;
	glm::vec3 spiral_[rays];                                  // the rays' directions before turning
	glm::vec3 directions_[interior * interior];               // of the texels of a probe's map

	glm::i64vec2 corner_ = glm::i64vec2(0);
	std::vector<glm::i64vec2> cells_;     // for each place in the wrapped grid, row by row: the cell that is there
	std::vector<uint32_t> updateCount_;   // for each probe: updates so far, to turn its rays differently each time
	std::vector<glm::vec4> atlas_;
	uint64_t seed_ = 0;
	bool started_ = false;
	int changedFirst_ = 0, changedLast_ = 0;
	uint64_t updates_ = 0, rays_ = 0;

	// The batch being traced, in the background
	Scene scene_;                         // the copy it is traced in
	int batchStart_ = 0;                  // its first probe
	int nextStart_ = 0;                   // the next batch's
	std::vector<Result> results_;
	JobPool::Batch batch_;
	bool tracing_ = false;
};
