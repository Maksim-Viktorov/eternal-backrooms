#pragma once

#include <glad/gl.h>

// Bloom: the glow around bright lights that a camera's lens, or the eye, adds. The lit picture is shrunk in six halving
// steps, each with a 13-tap filter, then grown back step by step with a 3 x 3 tent filter, each size added to the next
// bigger one (Jimenez 2014). That makes a wide, smooth glow from a few small passes instead of one huge blur.
class Bloom {
public:
	static const int levels = 6;    // from half the picture's size down to 1/64 of it

	Bloom();     // needs an OpenGL context
	~Bloom();
	Bloom(const Bloom &) = delete;
	Bloom &operator=(const Bloom &) = delete;

	// Make the glow of `hdr`, the lit picture, width x height pixels; it must be read with linear filtering.
	// Needs the empty vertex array bound.
	void draw(GLuint hdr, int width, int height);

	// The glow, at half the picture's size: the sum of all six sizes, so six times as bright as the light it spreads
	GLuint texture() const { return levels_[0].texture; }

private:
	void resize(int width, int height);
	void freeTargets();

	struct Level {
		int width = 0, height = 0;
		GLuint texture = 0, buffer = 0;
	};
	Level levels_[levels];
	int width_ = 0, height_ = 0;    // of the picture

	struct {
		GLuint id = 0;
		GLint sourceTexel, firstLevel;
	} downProgram_;
	struct {
		GLuint id = 0;
		GLint sourceTexel;
	} upProgram_;
};
