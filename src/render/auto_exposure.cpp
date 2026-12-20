#include <render/auto_exposure.h>

#include <render/gl_helpers.h>

#include <algorithm>
#include <cmath>

// The size of the copy that is measured: small, as only its mean matters, and a power of two, so that each of its
// mipmaps is the exact mean of 2 x 2 texels of the one below and the top one the exact mean of them all
static const int measureWidth = 256, measureHeight = 128;
static const int topLevel = 8;    // 256 x 128 halved 8 times is 1 x 1

// How fast the exposure adapts: the time constant, in which it moves 63% of the way; 92% in a second
static const float adaptationSeconds = 0.4f;

AutoExposure::AutoExposure() {
	measureProgram_.id = LoadProgram("fullscreen.vert", "exposure_measure.frag");
	measureProgram_.hdrTexel = glGetUniformLocation(measureProgram_.id, "hdrTexel");
	SetSamplers(measureProgram_.id, { "hdr" });

	adaptProgram_.id = LoadProgram("fullscreen.vert", "exposure_adapt.frag");
	adaptProgram_.topLevel = glGetUniformLocation(adaptProgram_.id, "topLevel");
	adaptProgram_.blend = glGetUniformLocation(adaptProgram_.id, "blend");
	SetSamplers(adaptProgram_.id, { "logLuminance", "previous" });
	glUniform1i(adaptProgram_.topLevel, topLevel);
	glUseProgram(0);

	// 32-bit floats, as the adaptation moves the exposure by only a few percent of a step each frame
	logLuminance_.texture = CreateTarget(GL_R32F, GL_RED, GL_FLOAT, measureWidth, measureHeight);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_NEAREST);    // so the mipmaps count
	glGenerateMipmap(GL_TEXTURE_2D);
	glGenFramebuffers(1, &logLuminance_.buffer);
	glBindFramebuffer(GL_FRAMEBUFFER, logLuminance_.buffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, logLuminance_.texture, 0);
	CheckComplete("exposure measurement");

	for (Target &target : adapted_) {
		target.texture = CreateTarget(GL_R32F, GL_RED, GL_FLOAT, 1, 1);
		const float zero = 0.0f;    // an exposure of 1; never read as it is, as the first frame adapts at once
		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1, 1, GL_RED, GL_FLOAT, &zero);
		glGenFramebuffers(1, &target.buffer);
		glBindFramebuffer(GL_FRAMEBUFFER, target.buffer);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.texture, 0);
		CheckComplete("exposure");
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

AutoExposure::~AutoExposure() {
	for (Target *target : { &logLuminance_, &adapted_[0], &adapted_[1] }) {
		glDeleteFramebuffers(1, &target->buffer);
		glDeleteTextures(1, &target->texture);
	}
	glDeleteProgram(measureProgram_.id);
	glDeleteProgram(adaptProgram_.id);
}

void AutoExposure::update(GLuint hdr, int width, int height, float seconds) {
	glDisable(GL_DEPTH_TEST);

	// Measure: the log of the luminance into the small copy
	glBindFramebuffer(GL_FRAMEBUFFER, logLuminance_.buffer);
	glViewport(0, 0, measureWidth, measureHeight);
	glUseProgram(measureProgram_.id);
	glUniform2f(measureProgram_.hdrTexel, 1.0f / width, 1.0f / height);
	BindTexture(0, GL_TEXTURE_2D, hdr);
	glDrawArrays(GL_TRIANGLES, 0, 3);

	// Adapt: from the last frame's exposure towards the one the mean asks for. The share of the way is the same for
	// equal times, however they are split into frames: 1 - e^(-seconds / adaptationSeconds).
	float blend = started_ ? 1.0f - std::exp(-std::max(seconds, 0.0f) / adaptationSeconds) : 1.0f;
	started_ = true;
	int next = 1 - current_;
	glBindFramebuffer(GL_FRAMEBUFFER, adapted_[next].buffer);
	glViewport(0, 0, 1, 1);
	glUseProgram(adaptProgram_.id);
	glUniform1f(adaptProgram_.blend, blend);
	BindTexture(0, GL_TEXTURE_2D, logLuminance_.texture);
	glGenerateMipmap(GL_TEXTURE_2D);    // the copy's mipmaps, down to the mean
	BindTexture(1, GL_TEXTURE_2D, adapted_[current_].texture);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	current_ = next;
}
