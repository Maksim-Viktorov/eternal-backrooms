#pragma once

#include <world/chunk.h>

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <functional>
#include <map>
#include <utility>

class World;

// Shadow maps (Williams 1978), made as in Lab 3: the maze seen from a light, keeping only how far away the nearest
// surface is in each direction. A point is in shadow if something nearer to the light hides it from the light.
//
// The flashlight's map is drawn every frame. The nearest lit ceiling panels each have one too, in a texture array:
// a panel lights the whole half-space below it, more than one camera can see, so its map has five square faces of
// 90 degrees (down, and the four sides), like a cube map without its top. The walls never move, so a panel's map is
// drawn once and kept for as long as the panel stays among the nearest; only a few new ones are drawn each frame.
class Shadows {
public:
	static const int flashlightSize = 1024;    // texels along each side of the flashlight's shadow map
	static const int panelSlots = 24;          // how many of the nearest lit panels have a shadow map
	static const int panelSize = 256;          // texels along each side of a panel map's face
	static const int panelFaces = 5;           // down, +x, -x, +z, -z
	static const int panelDrawsPerFrame = 4;   // new panel maps drawn in one frame at most

	Shadows();     // needs an OpenGL context
	~Shadows();
	Shadows(const Shadows &) = delete;
	Shadows &operator=(const Shadows &) = delete;

	// Draw the flashlight's shadow map, seen through lightViewProjection: the maze, then what drawMore draws, with the
	// map bound and set up the same way (the things that move, which the renderer draws)
	void drawFlashlight(const World &world, const glm::mat4 &lightViewProjection, const std::function<void()> &drawMore);
	// Empty the flashlight's shadow map, so that nothing is in its shadow (when the shadow maps are off)
	void clearFlashlight();

	// A depth texture set up for hardware depth comparison (sampler2DShadow)
	GLuint flashlightMap() const { return flashlightDepth_; }

	// Choose the panels that have a shadow map, the lit ones nearest to `centre` (measured from the origin),
	// and draw the maps of up to panelDrawsPerFrame panels that have none yet
	void updatePanels(const World &world, glm::vec3 centre);

	// The slot of the panel in `cell` (counted from the corner of the origin chunk) if its map is drawn, or -1.
	// Its faces are the layers slot * panelFaces to slot * panelFaces + 4 of panelMaps().
	int panelSlot(const World &world, glm::ivec2 cell) const;

	// A depth texture array set up for hardware depth comparison (sampler2DArrayShadow)
	GLuint panelMaps() const { return panelDepth_; }

	// Which slots hold a drawn map: bit s for slot s
	uint32_t drawnSlots() const;

	// The view-projection matrix of a panel map's face, for a light at `light`
	static glm::mat4 PanelFaceViewProjection(glm::vec3 light, int face);

private:
	struct Slot {
		bool used = false, drawn = false;
		int64_t cellX = 0, cellZ = 0;    // the panel's cell, counted from the very first chunk's corner
	};

	void drawPanel(const World &world, int slot);

	GLuint program_ = 0;
	GLint lightViewProjectionLocation_ = -1, chunkOffsetLocation_ = -1;
	GLuint flashlightBuffer_ = 0, flashlightDepth_ = 0;
	GLuint panelBuffer_ = 0, panelDepth_ = 0;
	Slot slots_[panelSlots];
	std::map<std::pair<int64_t, int64_t>, int> slotOfCell_;    // the slots in use, by their panel's cell
	uint64_t seed_ = 0;                                        // the maze the drawn maps belong to
};
