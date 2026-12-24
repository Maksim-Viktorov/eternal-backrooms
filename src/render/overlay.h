#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <string>
#include <vector>

// Text over the picture: the help, the stats and the captions. The letters come from stb_easy_font (Barrett), a small
// font made of rectangles, so it needs no texture: each letter is a few quads, drawn as triangles in one colour. Each
// block of text has a dark, see-through panel behind it, so that it can be read over any part of the maze.
class Overlay {
public:
	// Where a block of text goes
	enum class Place { TopLeft, TopRight, BottomMiddle };

	Overlay();    // needs an OpenGL context
	~Overlay();
	Overlay(const Overlay &) = delete;
	Overlay &operator=(const Overlay &) = delete;

	// Add a block of text for this frame, its lines split at '\n', in `colour` (its alpha fades the block, panel too), its
	// letters `size` times the usual size
	void add(const std::string &text, Place place, glm::vec4 colour = glm::vec4(1.0f), float size = 1.0f);

	// Draw the blocks added since the last draw over the frame buffer `target`, width x height pixels, and forget them.
	// The letters grow with the window: their pixels are a whole number of screen pixels, 2 at 720 lines at the usual
	// size, and 3 at 1.5 times it.
	void draw(GLuint target, int width, int height);

private:
	struct Block {
		std::string text;
		Place place;
		glm::vec4 colour;
		float size;
	};
	std::vector<Block> blocks_;
	GLuint program_ = 0, vertexArray_ = 0, buffer_ = 0;
	GLint viewportLocation_ = -1, colourLocation_ = -1;
	std::vector<char> quads_;              // stb_easy_font's output: 4 vertices a quad, 16 bytes a vertex
	std::vector<glm::vec2> triangles_;     // the same, as 2 triangles a quad, in screen pixels
};
