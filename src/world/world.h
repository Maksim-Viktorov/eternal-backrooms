#pragma once

#include <world/chunk.h>
#include <world/chunk_mesh.h>

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

// The endless maze around the player. Chunks near the player are built on a worker thread, uploaded to the GPU
// by the main thread (which owns OpenGL), and freed again once the player is far away.
//
// Floating origin (Thorne 2005): the camera, the player and the GPU measure positions from the corner of one chunk,
// the origin, which follows the player. Those positions stay within a few hundred metres, where a float is precise
// to a fraction of a millimetre, however far the player has gone. Only the chunk coordinates grow, and they are
// 64-bit integers. (At 1,000,000 m from the start, a float position would snap in steps of 6 cm.)

class World {
public:
	// Chunks within keepRadius of the origin's chunk (along x and along z) are built and kept;
	// those further than freeRadius are freed. The gap between the two stops chunks flickering in and out
	// when the player walks back and forth across a border.
	static const int keepRadius = 2;
	static const int freeRadius = 3;

	// Starts the worker thread. Needs an OpenGL context, because chunks are uploaded and drawn here.
	explicit World(uint64_t seed);
	~World();    // stops the worker and frees every chunk's GPU buffers
	World(const World &) = delete;
	World &operator=(const World &) = delete;

	uint64_t seed() const { return seed_; }
	void setSeed(uint64_t seed);    // a different maze: every chunk is freed and built again

	ChunkCoord origin() const { return origin_; }
	void setOrigin(ChunkCoord origin) { origin_ = origin; }

	// Where a chunk's corner is, measured from the origin
	glm::vec3 offsetOf(ChunkCoord coord) const;

	// The layout of a chunk that is loaded (built and uploaded), or NULL
	const ChunkLayout *layoutAt(ChunkCoord coord) const;

	// Once a frame. Builds missing chunks within keepRadius: the 3 x 3 around the origin straight away, so the player
	// never walks where nothing is built yet, and the rest on the worker, nearest first. Uploads finished chunks,
	// at most two a frame, and frees far ones. With everythingNow, every chunk within keepRadius is built straight away.
	void update(bool everythingNow);

	// The walls within `reach` metres of a point, measured from the origin, for collision
	void wallsNear(glm::vec2 point, float reach, std::vector<Rect> &walls) const;

	// Draw every chunk whose box is inside the view frustum of viewProjection. Sets the shader's chunkOffset uniform
	// for each chunk, and for the map view also zoneTint and chunkShade (pass -1 for uniforms the shader lacks).
	// Returns how many chunks were drawn.
	int draw(const glm::mat4 &viewProjection, GLint offsetLocation, GLint tintLocation, GLint shadeLocation) const;

	int chunksLoaded() const { return (int)chunks_.size(); }
	int chunksBuilt() const { return built_; }    // in total, since the start
	int chunksFreed() const { return freed_; }

private:
	// A chunk built on the worker, before its mesh is uploaded
	struct Built {
		uint64_t seed;
		ChunkCoord coord;
		ChunkLayout layout;
		std::vector<Rect> walls;
		ChunkMesh mesh;
	};

	// A chunk on the GPU. The mesh is gone; the layout and the walls stay for collision and later uses.
	struct Chunk {
		ChunkCoord coord;
		ChunkLayout layout;
		std::vector<Rect> walls;
		GLuint vertexArray = 0, vertexBuffer = 0, indexBuffer = 0;
		GLsizei indexCount = 0;
	};

	static std::unique_ptr<Built> Build(uint64_t seed, ChunkCoord coord);
	void upload(const Built &built);
	void free(Chunk &chunk);
	void work();    // the worker thread's loop

	uint64_t seed_;
	ChunkCoord origin_;
	std::map<ChunkCoord, std::unique_ptr<Chunk>> chunks_;
	std::vector<std::unique_ptr<Built>> waiting_;    // built, waiting to be uploaded
	int built_ = 0, freed_ = 0;

	// Shared with the worker, under mutex_
	std::mutex mutex_;
	std::condition_variable wake_;
	std::deque<std::pair<uint64_t, ChunkCoord>> requests_;    // (seed, chunk), nearest first
	std::vector<std::unique_ptr<Built>> finished_;
	bool busy_ = false;                                        // whether the worker is building busyChunk_ now
	std::pair<uint64_t, ChunkCoord> busyChunk_;
	bool quit_ = false;
	std::thread worker_;
};
