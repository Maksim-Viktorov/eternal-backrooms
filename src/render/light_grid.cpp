#include <render/light_grid.h>

#include <render/shadows.h>
#include <world/hash.h>
#include <world/world.h>

#include <algorithm>
#include <cmath>

// How much of its light a panel keeps, `distance` metres from where the panels fail out to `reach` metres: none within a
// third of the reach, and beyond it a stutter, off at random 12 times a second for a share of the time that shrinks
// towards the edge of the reach
static float Uneaten(float distance, float reach, uint8_t pattern, float time) {
	if (reach <= 0.0f || distance >= reach) return 1.0f;
	const float dead = reach / 3.0f;
	if (distance <= dead) return 0.0f;
	const float on = (distance - dead) / (reach - dead);
	return HashToUnit(Hash(pattern, (int64_t)(time * 12.0f), 0, Purpose::Lights)) < on ? 1.0f : 0.06f;
}

LightGrid::LightGrid() : texels_(size * size), rowSums_(size * size) {
	// 16-bit floats are plenty for brightness; texelFetch reads single texels exactly, whatever the filter
	glGenTextures(1, &texture_);
	glBindTexture(GL_TEXTURE_2D, texture_);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, size, size, 0, GL_RGBA, GL_FLOAT, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

LightGrid::~LightGrid() {
	glDeleteTextures(1, &texture_);
}

void LightGrid::update(const World &world, const Shadows *shadows, glm::vec3 centre, float time, glm::vec3 eaterPosition, float eaterReach) {
	// The grid is centred on the cell that `centre` is in
	glm::ivec2 centreCell((int)std::floor(centre.x / cellSize), (int)std::floor(centre.z / cellSize));
	corner_ = centreCell - glm::ivec2(size / 2);
	std::fill(texels_.begin(), texels_.end(), glm::vec4(0.0f));

	// Copy each loaded chunk's part of the grid. Chunks are counted from the origin chunk.
	const int64_t firstX = FloorDiv(corner_.x, chunkCells), lastX = FloorDiv(corner_.x + size - 1, chunkCells);
	const int64_t firstZ = FloorDiv(corner_.y, chunkCells), lastZ = FloorDiv(corner_.y + size - 1, chunkCells);
	const ChunkCoord origin = world.origin();
	for (int64_t cz = firstZ; cz <= lastZ; ++cz) {
		for (int64_t cx = firstX; cx <= lastX; ++cx) {
			const ChunkLayout *layout = world.layoutAt(ChunkCoord{ origin.x + cx, origin.z + cz });
			if (layout == NULL) continue;
			for (int z = 0; z < chunkCells; ++z) {
				for (int x = 0; x < chunkCells; ++x) {
					int gx = (int)cx * chunkCells + x - corner_.x, gz = (int)cz * chunkCells + z - corner_.y;
					if (gx < 0 || gz < 0 || gx >= size || gz >= size) continue;
					glm::vec4 &texel = texels_[gz * size + gx];
					texel.r = PanelBrightness(layout->light[z][x], layout->flicker[z][x], time);
					if (texel.r > 0.0f && eaterReach > 0.0f) {
						const glm::vec2 panel = (glm::vec2(corner_ + glm::ivec2(gx, gz)) + glm::vec2(0.5f, 0.375f)) * cellSize;
						texel.r *= Uneaten(glm::length(panel - glm::vec2(eaterPosition.x, eaterPosition.z)), eaterReach, layout->flicker[z][x], time);
					}
					if (texel.r > 0.0f && shadows != NULL) texel.g = 1.0f + shadows->panelSlot(world, corner_ + glm::ivec2(gx, gz));
					texel.b = (layout->wallX[z][x] ? 1.0f : 0.0f) + (layout->wallZ[z][x] ? 2.0f : 0.0f);
				}
			}
		}
	}

	// The light that bounces around a cell, roughly: the average brightness of the panels within 2 cells of it,
	// counting only cells that no wall hides. Worked out along x, then along z, which is cheap, and close enough.
	auto wallWest = [this](int gx, int gz) { return ((int)texels_[gz * size + gx].b & 1) != 0; };
	auto wallNorth = [this](int gx, int gz) { return ((int)texels_[gz * size + gx].b & 2) != 0; };
	for (int gz = 0; gz < size; ++gz) {
		for (int gx = 0; gx < size; ++gx) {
			glm::vec2 sum(texels_[gz * size + gx].r, 1.0f);
			for (int x = gx + 1; x <= gx + 2 && x < size && !wallWest(x, gz); ++x) sum += glm::vec2(texels_[gz * size + x].r, 1.0f);
			for (int x = gx - 1; x >= gx - 2 && x >= 0 && !wallWest(x + 1, gz); --x) sum += glm::vec2(texels_[gz * size + x].r, 1.0f);
			rowSums_[gz * size + gx] = sum;
		}
	}
	for (int gz = 0; gz < size; ++gz) {
		for (int gx = 0; gx < size; ++gx) {
			glm::vec2 sum = rowSums_[gz * size + gx];
			for (int z = gz + 1; z <= gz + 2 && z < size && !wallNorth(gx, z); ++z) sum += rowSums_[z * size + gx];
			for (int z = gz - 1; z >= gz - 2 && z >= 0 && !wallNorth(gx, z + 1); --z) sum += rowSums_[z * size + gx];
			texels_[gz * size + gx].a = sum.x / sum.y;
		}
	}

	glBindTexture(GL_TEXTURE_2D, texture_);
	glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, size, size, GL_RGBA, GL_FLOAT, texels_.data());
}
