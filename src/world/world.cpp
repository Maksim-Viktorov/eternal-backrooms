#include <world/world.h>

#include <algorithm>
#include <cstddef>

// How far apart two chunks are, counted in chunks along x or along z, whichever is more
static int64_t ChunkDistance(ChunkCoord a, ChunkCoord b) {
	int64_t dx = a.x - b.x, dz = a.z - b.z;
	return std::max(dx < 0 ? -dx : dx, dz < 0 ? -dz : dz);
}

// Nearer chunks first: by chunk distance, then by straight-line distance
static bool Nearer(ChunkCoord a, ChunkCoord b, ChunkCoord centre) {
	int64_t da = ChunkDistance(a, centre), db = ChunkDistance(b, centre);
	if (da != db) return da < db;
	int64_t ax = a.x - centre.x, az = a.z - centre.z, bx = b.x - centre.x, bz = b.z - centre.z;
	return ax * ax + az * az < bx * bx + bz * bz;
}

// Each zone's colour in the map view
static glm::vec3 ZoneColour(Zone zone) {
	switch (zone) {
	case Zone::YellowRooms: return glm::vec3(1.0f, 0.82f, 0.30f);
	case Zone::PillarHall: return glm::vec3(0.35f, 0.60f, 1.0f);
	case Zone::Overgrowth: return glm::vec3(0.35f, 0.90f, 0.35f);
	case Zone::DarkSector: return glm::vec3(0.62f, 0.30f, 0.90f);
	case Zone::FloodedTiles: return glm::vec3(0.30f, 0.90f, 0.90f);
	}
	return glm::vec3(1.0f);
}

World::World(uint64_t seed) : seed_(seed) {
	worker_ = std::thread(&World::work, this);
}

World::~World() {
	{
		std::lock_guard<std::mutex> lock(mutex_);
		quit_ = true;
	}
	wake_.notify_all();
	worker_.join();
	for (auto &entry : chunks_) free(*entry.second);
}

void World::setSeed(uint64_t seed) {
	seed_ = seed;
	for (auto &entry : chunks_) free(*entry.second);
	freed_ += (int)chunks_.size();
	chunks_.clear();
	waiting_.clear();
	std::lock_guard<std::mutex> lock(mutex_);
	requests_.clear();
	finished_.clear();    // a chunk the worker is building now has the old seed, so update() will drop it
}

const ChunkLayout *World::layoutAt(ChunkCoord coord) const {
	auto it = chunks_.find(coord);
	return it == chunks_.end() ? NULL : &it->second->layout;
}

glm::vec3 World::offsetOf(ChunkCoord coord) const {
	return glm::vec3((float)(coord.x - origin_.x) * chunkSize, 0.0f, (float)(coord.z - origin_.z) * chunkSize);
}

std::unique_ptr<World::Built> World::Build(uint64_t seed, ChunkCoord coord) {
	std::unique_ptr<Built> built(new Built);
	built->seed = seed;
	built->coord = coord;
	built->layout = GenerateChunk(seed, coord);
	built->walls = ChunkWalls(built->layout);
	built->mesh = BuildChunkMesh(built->layout);
	return built;
}

void World::upload(const Built &built) {
	std::unique_ptr<Chunk> chunk(new Chunk);
	chunk->coord = built.coord;
	chunk->layout = built.layout;
	chunk->walls = built.walls;

	// One vertex buffer with all the attributes side by side, and an index buffer; the vertex array object
	// remembers how they feed the shader's inputs, so drawing only binds it
	glGenVertexArrays(1, &chunk->vertexArray);
	glBindVertexArray(chunk->vertexArray);
	glGenBuffers(1, &chunk->vertexBuffer);
	glBindBuffer(GL_ARRAY_BUFFER, chunk->vertexBuffer);
	glBufferData(GL_ARRAY_BUFFER, built.mesh.vertices.size() * sizeof(WorldVertex), built.mesh.vertices.data(), GL_STATIC_DRAW);
	const GLsizei stride = sizeof(WorldVertex);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(WorldVertex, position));
	glEnableVertexAttribArray(1);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(WorldVertex, normal));
	glEnableVertexAttribArray(2);
	glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(WorldVertex, uv));
	glEnableVertexAttribArray(3);
	glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(WorldVertex, material));
	glGenBuffers(1, &chunk->indexBuffer);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, chunk->indexBuffer);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, built.mesh.indices.size() * sizeof(uint32_t), built.mesh.indices.data(), GL_STATIC_DRAW);
	glBindVertexArray(0);
	chunk->indexCount = (GLsizei)built.mesh.indices.size();

	chunks_[built.coord] = std::move(chunk);
	++built_;
}

void World::free(Chunk &chunk) {
	glDeleteBuffers(1, &chunk.vertexBuffer);
	glDeleteBuffers(1, &chunk.indexBuffer);
	glDeleteVertexArrays(1, &chunk.vertexArray);
}

void World::update(bool everythingNow) {
	// Take the chunks the worker has finished
	{
		std::lock_guard<std::mutex> lock(mutex_);
		for (auto &built : finished_) waiting_.push_back(std::move(built));
		finished_.clear();
	}
	// and drop those that are no longer wanted: an old seed, too far away by now, or already built here
	waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(), [this](const std::unique_ptr<Built> &b) {
		return b->seed != seed_ || ChunkDistance(b->coord, origin_) > keepRadius || chunks_.count(b->coord) > 0;
	}), waiting_.end());

	// Free the chunks that are far away, GPU buffers included
	for (auto it = chunks_.begin(); it != chunks_.end();) {
		if (ChunkDistance(it->first, origin_) > freeRadius) {
			free(*it->second);
			it = chunks_.erase(it);
			++freed_;
		} else {
			++it;
		}
	}

	// Upload at most two finished chunks a frame, nearest first, so that a burst of them never makes one frame slow
	std::sort(waiting_.begin(), waiting_.end(), [this](const std::unique_ptr<Built> &a, const std::unique_ptr<Built> &b) {
		return Nearer(a->coord, b->coord, origin_);
	});
	for (int uploads = 0; !waiting_.empty() && (uploads < 2 || everythingNow); ++uploads) {
		upload(*waiting_.front());
		waiting_.erase(waiting_.begin());
	}

	// The chunks right around the player must exist now (at the start, after a teleport or a new seed)
	const int nowRadius = everythingNow ? keepRadius : 1;
	for (int dz = -nowRadius; dz <= nowRadius; ++dz) {
		for (int dx = -nowRadius; dx <= nowRadius; ++dx) {
			ChunkCoord c = { origin_.x + dx, origin_.z + dz };
			if (chunks_.count(c) > 0) continue;
			auto ready = std::find_if(waiting_.begin(), waiting_.end(), [c](const std::unique_ptr<Built> &b) { return b->coord == c; });
			if (ready != waiting_.end()) {
				upload(**ready);
				waiting_.erase(ready);
			} else {
				upload(*Build(seed_, c));
			}
		}
	}

	// Ask the worker for the rest, nearest first. The new list replaces the old one, so after a teleport
	// it stops building chunks around the place the player has left.
	std::vector<ChunkCoord> wanted;
	for (int dz = -keepRadius; dz <= keepRadius; ++dz) {
		for (int dx = -keepRadius; dx <= keepRadius; ++dx) {
			ChunkCoord c = { origin_.x + dx, origin_.z + dz };
			bool ready = std::any_of(waiting_.begin(), waiting_.end(), [c](const std::unique_ptr<Built> &b) { return b->coord == c; });
			if (chunks_.count(c) == 0 && !ready) wanted.push_back(c);
		}
	}
	std::sort(wanted.begin(), wanted.end(), [this](ChunkCoord a, ChunkCoord b) { return Nearer(a, b, origin_); });
	{
		std::lock_guard<std::mutex> lock(mutex_);
		requests_.clear();
		for (ChunkCoord c : wanted) {
			bool beingBuilt = busy_ && busyChunk_.first == seed_ && busyChunk_.second == c;
			if (!beingBuilt) requests_.push_back(std::make_pair(seed_, c));
		}
	}
	wake_.notify_one();
}

void World::wallsNear(glm::vec2 point, float reach, std::vector<Rect> &walls) const {
	walls.clear();
	for (int dz = -1; dz <= 1; ++dz) {
		for (int dx = -1; dx <= 1; ++dx) {
			auto it = chunks_.find(ChunkCoord{ origin_.x + dx, origin_.z + dz });
			if (it == chunks_.end()) continue;
			glm::vec2 offset = glm::vec2((float)dx, (float)dz) * chunkSize;
			for (const Rect &r : it->second->walls) {
				Rect moved = { r.min + offset, r.max + offset };
				if (glm::length(point - glm::clamp(point, moved.min, moved.max)) <= reach) walls.push_back(moved);
			}
		}
	}
}

int World::draw(const glm::mat4 &viewProjection, GLint offsetLocation, GLint tintLocation, GLint shadeLocation) const {
	// The six planes of the view frustum, from the rows of the view-projection matrix (Gribb and Hartmann 2001).
	// A point p is inside the frustum when dot(plane.xyz, p) + plane.w >= 0 for all six.
	glm::vec4 row[4];
	for (int i = 0; i < 4; ++i) row[i] = glm::vec4(viewProjection[0][i], viewProjection[1][i], viewProjection[2][i], viewProjection[3][i]);
	const glm::vec4 planes[6] = { row[3] + row[0], row[3] - row[0], row[3] + row[1], row[3] - row[1], row[3] + row[2], row[3] - row[2] };

	int drawn = 0;
	for (const auto &entry : chunks_) {
		const Chunk &chunk = *entry.second;
		glm::vec3 lo = offsetOf(chunk.coord), hi = lo + glm::vec3(chunkSize, ceilingHeight, chunkSize);
		bool visible = true;
		for (const glm::vec4 &p : planes) {
			// The box's corner furthest along the plane's normal: if even that one is outside, the whole box is
			glm::vec3 corner(p.x > 0.0f ? hi.x : lo.x, p.y > 0.0f ? hi.y : lo.y, p.z > 0.0f ? hi.z : lo.z);
			if (glm::dot(glm::vec3(p), corner) + p.w < 0.0f) {
				visible = false;
				break;
			}
		}
		if (!visible) continue;

		glUniform3fv(offsetLocation, 1, &lo[0]);
		if (tintLocation >= 0) {
			glm::vec3 tint = ZoneColour(chunk.layout.zone);
			glUniform3fv(tintLocation, 1, &tint[0]);
		}
		// In the map view, chunks that are kept only until the player is far enough to free them are dimmed
		if (shadeLocation >= 0) glUniform1f(shadeLocation, ChunkDistance(chunk.coord, origin_) > keepRadius ? 0.35f : 1.0f);
		glBindVertexArray(chunk.vertexArray);
		glDrawElements(GL_TRIANGLES, chunk.indexCount, GL_UNSIGNED_INT, (void *)0);
		++drawn;
	}
	glBindVertexArray(0);
	return drawn;
}

void World::work() {
	std::unique_lock<std::mutex> lock(mutex_);
	for (;;) {
		wake_.wait(lock, [this] { return quit_ || !requests_.empty(); });
		if (quit_) return;
		std::pair<uint64_t, ChunkCoord> job = requests_.front();
		requests_.pop_front();
		busy_ = true;
		busyChunk_ = job;

		lock.unlock();    // building takes the time; the main thread can change the requests meanwhile
		std::unique_ptr<Built> built = Build(job.first, job.second);
		lock.lock();

		busy_ = false;
		finished_.push_back(std::move(built));
	}
}
