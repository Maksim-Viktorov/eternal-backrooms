#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <vector>

class World;

// The light grid: a small texture of the 64 x 64 cells around the player, one texel per cell, filled in again
// every frame from the chunks that are loaded. Its red channel is how brightly the cell's ceiling panel shines
// right now (0 if the cell has none, or a dead one). The lighting pass looks up the panels near each pixel here,
// so lights need no list, however many of them the maze has.
class LightGrid {
public:
	static const int size = 64;    // cells along x and along z: 160 m, more than the haze lets the player see

	LightGrid();
	~LightGrid();
	LightGrid(const LightGrid &) = delete;
	LightGrid &operator=(const LightGrid &) = delete;

	// Fill the grid around the cell of `centre` (measured from the origin) and upload it. time is in seconds of game time.
	void update(const World &world, glm::vec3 centre, float time);

	GLuint texture() const { return texture_; }

	// The cell of texel (0, 0), counted in cells from the corner of the origin chunk
	glm::ivec2 corner() const { return corner_; }

private:
	GLuint texture_ = 0;
	glm::ivec2 corner_ = glm::ivec2(0);
	std::vector<glm::vec4> texels_;
};
