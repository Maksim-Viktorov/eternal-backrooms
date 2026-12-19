#include <render/shadows.h>

#include <render/shader.h>
#include <world/world.h>

#include <iostream>

Shadows::Shadows() {
	program_ = LoadShadersFromFile(PROJECT_DIR "/shaders/shadow.vert", PROJECT_DIR "/shaders/shadow.frag");
	lightViewProjectionLocation_ = glGetUniformLocation(program_, "lightViewProjection");
	chunkOffsetLocation_ = glGetUniformLocation(program_, "chunkOffset");

	// The depth texture is read with comparison: the GPU compares a point's depth with the map's, and with linear
	// filtering it blends four such comparisons, which already softens the shadow's edge a little
	glGenTextures(1, &flashlightDepth_);
	glBindTexture(GL_TEXTURE_2D, flashlightDepth_);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, flashlightSize, flashlightSize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);

	glGenFramebuffers(1, &flashlightBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, flashlightBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, flashlightDepth_, 0);
	glDrawBuffer(GL_NONE);    // depth only
	glReadBuffer(GL_NONE);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		std::cerr << "The flashlight's shadow frame buffer is not complete." << std::endl;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

Shadows::~Shadows() {
	glDeleteFramebuffers(1, &flashlightBuffer_);
	glDeleteTextures(1, &flashlightDepth_);
	glDeleteProgram(program_);
}

void Shadows::drawFlashlight(const World &world, const glm::mat4 &lightViewProjection) {
	glBindFramebuffer(GL_FRAMEBUFFER, flashlightBuffer_);
	glViewport(0, 0, flashlightSize, flashlightSize);
	glEnable(GL_DEPTH_TEST);
	glClear(GL_DEPTH_BUFFER_BIT);
	// Keep only the faces turned away from the light. Every wall and pillar is a closed box, so the map then holds
	// their far sides, and the near sides, which the light does reach, are always in front of what the map holds:
	// they cannot shadow themselves ("shadow acne"), with no bias to tune
	glEnable(GL_CULL_FACE);
	glCullFace(GL_FRONT);
	glUseProgram(program_);
	glUniformMatrix4fv(lightViewProjectionLocation_, 1, GL_FALSE, &lightViewProjection[0][0]);
	world.draw(lightViewProjection, chunkOffsetLocation_, -1, -1);
	glCullFace(GL_BACK);
}
