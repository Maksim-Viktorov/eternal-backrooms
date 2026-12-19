#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

class World;

// Shadow maps (Williams 1978), made as in Lab 3: the maze seen from a light, keeping only how far away the nearest
// surface is in each direction. A point is in shadow if something nearer to the light hides it from the light.
class Shadows {
public:
	static const int flashlightSize = 1024;    // texels along each side of the flashlight's shadow map

	Shadows();     // needs an OpenGL context
	~Shadows();
	Shadows(const Shadows &) = delete;
	Shadows &operator=(const Shadows &) = delete;

	// Draw the flashlight's shadow map, seen through lightViewProjection
	void drawFlashlight(const World &world, const glm::mat4 &lightViewProjection);

	// A depth texture set up for hardware depth comparison (sampler2DShadow)
	GLuint flashlightMap() const { return flashlightDepth_; }

private:
	GLuint program_ = 0;
	GLint lightViewProjectionLocation_ = -1, chunkOffsetLocation_ = -1;
	GLuint flashlightBuffer_ = 0, flashlightDepth_ = 0;
};
