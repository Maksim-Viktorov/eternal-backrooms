#include <render/bloom.h>

#include <render/gl_helpers.h>

#include <algorithm>

Bloom::Bloom() {
	downProgram_.id = LoadProgram("fullscreen.vert", "bloom_down.frag");
	downProgram_.sourceTexel = glGetUniformLocation(downProgram_.id, "sourceTexel");
	downProgram_.firstLevel = glGetUniformLocation(downProgram_.id, "firstLevel");
	SetSamplers(downProgram_.id, { "source" });

	upProgram_.id = LoadProgram("fullscreen.vert", "bloom_up.frag");
	upProgram_.sourceTexel = glGetUniformLocation(upProgram_.id, "sourceTexel");
	SetSamplers(upProgram_.id, { "source" });
	glUseProgram(0);
}

Bloom::~Bloom() {
	freeTargets();
	glDeleteProgram(downProgram_.id);
	glDeleteProgram(upProgram_.id);
}

void Bloom::freeTargets() {
	for (Level &level : levels_) {
		glDeleteFramebuffers(1, &level.buffer);
		glDeleteTextures(1, &level.texture);
		level = Level();
	}
}

void Bloom::resize(int width, int height) {
	freeTargets();
	width_ = width;
	height_ = height;
	for (int i = 0; i < levels; ++i) {
		Level &level = levels_[i];
		level.width = std::max(1, width >> (i + 1));
		level.height = std::max(1, height >> (i + 1));
		// Three small floats per texel: still HDR, at half the memory traffic of four 16-bit ones; the glow needs no alpha.
		// Read with bilinear filtering, which the filters rely on.
		level.texture = CreateTarget(GL_R11F_G11F_B10F, GL_RGB, GL_FLOAT, level.width, level.height);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glGenFramebuffers(1, &level.buffer);
		glBindFramebuffer(GL_FRAMEBUFFER, level.buffer);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, level.texture, 0);
		CheckComplete("bloom");
	}
}

void Bloom::draw(GLuint hdr, int width, int height) {
	if (width != width_ || height != height_) resize(width, height);
	glDisable(GL_DEPTH_TEST);

	// Shrink: the lit picture into level 0, level 0 into level 1, and so on
	glUseProgram(downProgram_.id);
	GLuint source = hdr;
	int sourceWidth = width, sourceHeight = height;
	for (int i = 0; i < levels; ++i) {
		glBindFramebuffer(GL_FRAMEBUFFER, levels_[i].buffer);
		glViewport(0, 0, levels_[i].width, levels_[i].height);
		glUniform2f(downProgram_.sourceTexel, 1.0f / sourceWidth, 1.0f / sourceHeight);
		glUniform1i(downProgram_.firstLevel, i == 0 ? 1 : 0);
		BindTexture(0, GL_TEXTURE_2D, source);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		source = levels_[i].texture;
		sourceWidth = levels_[i].width;
		sourceHeight = levels_[i].height;
	}

	// Grow back: each level spread over the next bigger one and added to it, from the smallest up to level 0
	glUseProgram(upProgram_.id);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE);
	for (int i = levels - 1; i > 0; --i) {
		glBindFramebuffer(GL_FRAMEBUFFER, levels_[i - 1].buffer);
		glViewport(0, 0, levels_[i - 1].width, levels_[i - 1].height);
		glUniform2f(upProgram_.sourceTexel, 1.0f / levels_[i].width, 1.0f / levels_[i].height);
		BindTexture(0, GL_TEXTURE_2D, levels_[i].texture);
		glDrawArrays(GL_TRIANGLES, 0, 3);
	}
	glDisable(GL_BLEND);
}
