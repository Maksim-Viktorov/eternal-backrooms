#include <render/gl_helpers.h>

#include <render/shader.h>

#include <iostream>
#include <string>

GLuint LoadProgram(const char *vertexFile, const char *fragmentFile) {
	std::string folder = PROJECT_DIR "/shaders/";
	return LoadShadersFromFile((folder + vertexFile).c_str(), (folder + fragmentFile).c_str());
}

void SetSamplers(GLuint program, const std::vector<const char *> &names) {
	glUseProgram(program);
	for (size_t unit = 0; unit < names.size(); ++unit) glUniform1i(glGetUniformLocation(program, names[unit]), (GLint)unit);
}

void BindTexture(int unit, GLenum target, GLuint texture) {
	glActiveTexture(GL_TEXTURE0 + unit);
	glBindTexture(target, texture);
}

GLuint CreateTarget(GLenum internalFormat, GLenum format, GLenum type, int width, int height) {
	GLuint texture;
	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, type, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	return texture;
}

void CheckComplete(const char *name) {
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		std::cerr << "The " << name << " frame buffer is not complete." << std::endl;
	}
}
