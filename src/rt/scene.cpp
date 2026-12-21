#include <rt/scene.h>

#include <world/chunk_mesh.h>
#include <world/hash.h>

#include <algorithm>
#include <cmath>

TracedMesh::TracedMesh(const PropMesh &prop) {
	for (const WorldVertex &v : prop.mesh.vertices) {
		positions.push_back(v.position);
		normals.push_back(v.normal);
		uvs.push_back(v.uv);
	}
	indices = prop.mesh.indices;
	for (size_t k = 0; k < indices.size(); k += 3) materials.push_back((uint8_t)(prop.mesh.vertices[indices[k]].material + 0.5f));
	bvh.build(positions, indices);
}

void Scene::setCreatures(const std::vector<std::shared_ptr<const TracedMesh>> &posed) {
	creatures = posed;
	creatureIndices.clear();
	for (Cell &c : cells) c.creatureCount = 0;
	// Which cells each one's box covers, clipped to the grid; counted, then listed cell by cell (a counting sort)
	auto covered = [&](const TracedMesh &mesh, glm::ivec2 &lo, glm::ivec2 &hi) {
		lo = glm::max(glm::ivec2(glm::floor(glm::vec2(mesh.bvh.lo().x, mesh.bvh.lo().z) / cellSize)) - corner, glm::ivec2(0));
		hi = glm::min(glm::ivec2(glm::floor(glm::vec2(mesh.bvh.hi().x, mesh.bvh.hi().z) / cellSize)) - corner, glm::ivec2(size - 1));
	};
	std::vector<int> count(cells.size(), 0);
	for (const std::shared_ptr<const TracedMesh> &creature : creatures) {
		glm::ivec2 lo, hi;
		covered(*creature, lo, hi);
		for (int z = lo.y; z <= hi.y; ++z) {
			for (int x = lo.x; x <= hi.x; ++x) ++count[z * size + x];
		}
	}
	int next = 0;
	for (size_t i = 0; i < cells.size(); ++i) {
		cells[i].firstCreature = (uint16_t)next;
		next += std::min(count[i], 255);
	}
	creatureIndices.resize(next);
	for (size_t k = 0; k < creatures.size(); ++k) {
		glm::ivec2 lo, hi;
		covered(*creatures[k], lo, hi);
		for (int z = lo.y; z <= hi.y; ++z) {
			for (int x = lo.x; x <= hi.x; ++x) {
				Cell &c = cells[z * size + x];
				if (c.creatureCount < 255) creatureIndices[c.firstCreature + c.creatureCount++] = (uint16_t)k;
			}
		}
	}
}

TracedSkin::TracedSkin(const std::vector<SkinnedVertex> &vertices, const std::vector<uint32_t> &indices) : vertices_(vertices) {
	for (const SkinnedVertex &v : vertices) {
		bind_.positions.push_back(v.position);
		bind_.normals.push_back(v.normal);
		bind_.uvs.push_back(v.uv);
	}
	bind_.indices = indices;
	bind_.materials.assign(indices.size() / 3, 0);
	bind_.bvh.build(bind_.positions, bind_.indices);
}

std::shared_ptr<const TracedMesh> TracedSkin::pose(const glm::mat4 &model, const std::vector<glm::mat4> &skinning, int material) const {
	std::shared_ptr<TracedMesh> mesh = std::make_shared<TracedMesh>(bind_);
	for (size_t i = 0; i < vertices_.size(); ++i) {
		const SkinnedVertex &v = vertices_[i];
		glm::mat4 skin(0.0f);
		for (int k = 0; k < 4; ++k) {
			if (v.weights[k] > 0.0f && v.joints[k] < skinning.size()) skin += v.weights[k] * skinning[v.joints[k]];
		}
		mesh->positions[i] = glm::vec3(model * skin * glm::vec4(v.position, 1.0f));
		mesh->normals[i] = glm::normalize(glm::mat3(model) * glm::mat3(skin) * v.normal);
	}
	std::fill(mesh->materials.begin(), mesh->materials.end(), (uint8_t)material);
	mesh->bvh.refit(mesh->positions, mesh->indices);
	return mesh;
}

std::vector<std::shared_ptr<const TracedMesh>> MakePropMeshes() {
	std::vector<std::shared_ptr<const TracedMesh>> meshes;
	for (int k = 0; k < propKindCount; ++k) meshes.push_back(std::make_shared<const TracedMesh>(PropMeshOf((PropKind)k)));
	return meshes;
}

void Scene::build(glm::ivec2 corner, const std::function<const ChunkLayout *(glm::ivec2 chunk)> &layoutAt,
	const glm::vec4 *lightTexels) {
	using namespace CellBits;
	const int n = chunkCells;
	this->corner = corner;
	cells.assign(size * size, Cell());
	if (lightTexels != NULL) {
		for (int i = 0; i < size * size; ++i) cells[i].bounce = lightTexels[i].a;    // also where no chunk is loaded
	}
	puddles.clear();
	props.clear();
	creatures.clear();
	creatureIndices.clear();
	struct Found {
		int cell;
		SceneProp prop;
	};
	std::vector<Found> found;

	// Every chunk that has cells in the grid, counted from the origin chunk
	const int firstX = (int)FloorDiv(corner.x, n), lastX = (int)FloorDiv(corner.x + size - 1, n);
	const int firstZ = (int)FloorDiv(corner.y, n), lastZ = (int)FloorDiv(corner.y + size - 1, n);
	for (int cz = firstZ; cz <= lastZ; ++cz) {
		for (int cx = firstX; cx <= lastX; ++cx) {
			const ChunkLayout *layout = layoutAt(glm::ivec2(cx, cz));
			if (layout == NULL) continue;
			const ChunkLayout &l = *layout;
			const ZoneLook look = LookOf(l.zone);
			const glm::ivec2 chunkCell(cx * n, cz * n);
			const glm::vec2 offset = glm::vec2(chunkCell) * cellSize;
			auto index = [&](int x, int z) {    // where cell (x, z) of the chunk is in the grid, or -1
				glm::ivec2 g = chunkCell + glm::ivec2(x, z) - corner;
				return (g.x < 0 || g.y < 0 || g.x >= size || g.y >= size) ? -1 : g.y * size + g.x;
			};

			for (int z = 0; z < n; ++z) {
				for (int x = 0; x < n; ++x) {
					int i = index(x, z);
					if (i < 0) continue;
					Cell &c = cells[i];
					uint32_t f = 0;
					if (l.wallX[z][x]) f |= wallWest;
					if (l.wallX[z][x + 1]) f |= wallEast;
					if (l.wallZ[z][x]) f |= wallNorth;
					if (l.wallZ[z + 1][x]) f |= wallSouth;
					// The faces that look into this cell: of the edge on its low side, the one towards +x (or +z)
					if (l.mirrorX[z][x] & 2) f |= mirrorWest;
					if (l.mirrorX[z][x + 1] & 1) f |= mirrorEast;
					if (l.mirrorZ[z][x] & 2) f |= mirrorNorth;
					if (l.mirrorZ[z + 1][x] & 1) f |= mirrorSouth;
					if (PostAt(l, x, z)) f |= postNorthWest;
					if (PostAt(l, x + 1, z)) f |= postNorthEast;
					if (PostAt(l, x, z + 1)) f |= postSouthWest;
					if (PostAt(l, x + 1, z + 1)) f |= postSouthEast;
					if (l.light[z][x] != Light::None) f |= panel;
					if (PoolAt(l, x, z)) {
						// A pool never touches its chunk's border, so its neighbours are in the same chunk
						f |= pool;
						if (!PoolAt(l, x - 1, z)) f |= poolWest;
						if (!PoolAt(l, x + 1, z)) f |= poolEast;
						if (!PoolAt(l, x, z - 1)) f |= poolNorth;
						if (!PoolAt(l, x, z + 1)) f |= poolSouth;
					}
					if (lightTexels != NULL) {
						const glm::vec4 &texel = lightTexels[i];
						c.brightness = texel.r;
						if (texel.g > 0.5f) f |= shadowMap;
					} else {
						c.brightness = PanelBrightness(l.light[z][x], l.flicker[z][x], 0.0f);
					}
					c.flags = f;
					c.floorMaterial = (uint8_t)look.floor;
					c.wallMaterial = (uint8_t)look.walls;
				}
			}

			// A pillar stands at a cell corner, never on a border, so all four cells round it are in this chunk
			for (const glm::ivec2 &p : l.pillars) {
				int i;
				if ((i = index(p.x - 1, p.y - 1)) >= 0) cells[i].flags |= pillarSouthEast;
				if ((i = index(p.x, p.y - 1)) >= 0) cells[i].flags |= pillarSouthWest;
				if ((i = index(p.x - 1, p.y)) >= 0) cells[i].flags |= pillarNorthEast;
				if ((i = index(p.x, p.y)) >= 0) cells[i].flags |= pillarNorthWest;
			}
			for (const Puddle &p : l.puddles) {
				int i = index(p.cell.x, p.cell.y);
				if (i < 0) continue;
				cells[i].puddle = (int16_t)puddles.size();
				Puddle moved = p;
				moved.centre += offset;
				puddles.push_back(moved);
			}
			for (const Prop &p : l.props) {
				glm::ivec2 cell = glm::ivec2(glm::floor(p.position / cellSize));
				int i = index(cell.x, cell.y);
				if (i >= 0) {
					const glm::vec3 at(p.position.x + offset.x, 0.0f, p.position.y + offset.y);
					found.push_back(Found{ i, SceneProp{ p.kind, at, glm::vec2(std::cos(p.yaw), std::sin(p.yaw)) } });
				}
			}
		}
	}

	std::stable_sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.cell < b.cell; });
	for (const Found &f : found) {
		Cell &c = cells[f.cell];
		if (c.propCount == 0) c.firstProp = (uint16_t)props.size();
		++c.propCount;
		props.push_back(f.prop);
	}
}
