#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <vector>

class Shadows;
class World;

// The light grid: a small texture of the 64 x 64 cells around the player, one texel per cell, filled in again
// every frame from the chunks that are loaded. The lighting pass looks up the panels near each pixel here,
// so lights need no list, however many of them the maze has.
//   R  how brightly the cell's ceiling panel shines right now (0 if the cell has none, or a dead one, or the Hollow
//      has put it out: near the monster the panels fail, src/creatures/director.h)
//   G  1 + the slot of the panel's shadow map (see render/shadows.h), or 0 if it has none drawn
//   B  the cell's walls, the wall map: 1 for a wall on its west edge (lowest x), plus 2 for one on its north edge
//      (lowest z). The other two edges belong to the neighbouring cells.
//   A  the average brightness of the panels within 2 cells that no wall hides, for the light that bounces around
class LightGrid {
public:
	static const int size = 64;    // cells along x and along z: 160 m, more than the haze lets the player see

	LightGrid();
	~LightGrid();
	LightGrid(const LightGrid &) = delete;
	LightGrid &operator=(const LightGrid &) = delete;

	// Fill the grid around the cell of `centre` (measured from the origin) and upload it. time is in seconds of game time.
	// The panels within eaterReach metres of eaterPosition fail: dead within a third of that, stuttering beyond, the
	// nearer the more often off.
	// `shadows` gives each panel's shadow map; NULL leaves every panel without one, when the shadow maps are off.
	void update(const World &world, const Shadows *shadows, glm::vec3 centre, float time, glm::vec3 eaterPosition, float eaterReach);

	GLuint texture() const { return texture_; }

	// The cell of texel (0, 0), counted in cells from the corner of the origin chunk
	glm::ivec2 corner() const { return corner_; }

	// The texels as last uploaded, row by row (for the ray tracer's snapshot)
	const glm::vec4 *texels() const { return texels_.data(); }

private:
	GLuint texture_ = 0;
	glm::ivec2 corner_ = glm::ivec2(0);
	std::vector<glm::vec4> texels_;
	std::vector<glm::vec2> rowSums_;    // for the bounced light: (sum of brightness, number of cells) along x
};
