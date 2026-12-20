#pragma once

#include <glad/gl.h>

#include <vector>

// Small OpenGL helpers that the rendering passes share

// Load a program from two files in the shaders folder, such as "fullscreen.vert" and "lighting.frag"
GLuint LoadProgram(const char *vertexFile, const char *fragmentFile);

// Tell a program which texture unit each of its samplers reads: the first name unit 0, the next unit 1, and so on
void SetSamplers(GLuint program, const std::vector<const char *> &names);

void BindTexture(int unit, GLenum target, GLuint texture);

// A texture to draw into, one texel per pixel, read back without filtering
GLuint CreateTarget(GLenum internalFormat, GLenum format, GLenum type, int width, int height);

// Warn if the frame buffer bound now is not complete; `name` says which one it is
void CheckComplete(const char *name);
