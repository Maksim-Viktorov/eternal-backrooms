#pragma once

#include <glad/gl.h>

// Automatic exposure: like an eye, the picture adapts to how bright the view is. Each frame the mean of the log of the
// lit picture's luminance is measured, through a small copy and its mipmaps, and the exposure moves towards the one
// that maps that mean to a set grey, over about a second. The mean of the logs (the geometric mean) is used, so that a
// few very bright panels cannot darken everything else. Limits keep the exposure within a factor of two of the lit
// corridors' own, so the dark sectors stay dark.
class AutoExposure {
public:
	AutoExposure();     // needs an OpenGL context
	~AutoExposure();
	AutoExposure(const AutoExposure &) = delete;
	AutoExposure &operator=(const AutoExposure &) = delete;

	// Measure `hdr`, the lit picture, width x height pixels, read with linear filtering, and adapt to it, `seconds`
	// after the last call; the first call adapts at once. Needs the empty vertex array bound.
	void update(GLuint hdr, int width, int height, float seconds);

	// A 1 x 1 texture holding the log of the exposure to use
	GLuint texture() const { return adapted_[current_].texture; }

private:
	struct Target {
		GLuint texture = 0, buffer = 0;
	};
	Target logLuminance_;    // 256 x 128, with mipmaps: the top one, 1 x 1, holds the mean
	Target adapted_[2];      // the log of the exposure, in turns: the last frame's is read while this frame's is drawn
	int current_ = 0;        // which of adapted_ holds the latest
	bool started_ = false;

	struct {
		GLuint id = 0;
		GLint hdrTexel;
	} measureProgram_;
	struct {
		GLuint id = 0;
		GLint topLevel, blend;
	} adaptProgram_;
};
