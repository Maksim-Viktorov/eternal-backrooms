#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <cstdint>
#include <string>
#include <vector>

// An RGBA image in memory, 8 bits per channel, top row first (as stb_image loads them, and as OpenGL takes them
// for texture coordinates whose V = 0 is the top of the image)
struct Image {
	int width = 0;
	int height = 0;
	std::vector<uint8_t> pixels;
};

// Load an image file as RGBA. If the file is missing, broken or not size x size pixels, this prints a warning
// and gives a magenta checkerboard of that size instead, so the program still runs and the problem is easy to see.
Image LoadImage(const std::string &path, int size);

// Images made in code. Each one repeats seamlessly in both directions.
Image MakeWallpaper(int size);     // pale yellow wallpaper with thin stripes and small diamonds
Image MakePoolTiles(int size);     // 8 x 8 white tiles with grey grout
Image MakePanel(int size);         // a fluorescent ceiling panel: a metal frame round a diffuser
Image MakeSolid(int size, glm::vec3 colour);    // one colour all over (sRGB, channels in 0..1)

// A texture array of square colour images of the same size, one layer each.
// The images are sRGB, so OpenGL turns them into linear colour when the shader reads them.
// With mipmaps, trilinear filtering, and anisotropic filtering where the driver offers it.
GLuint CreateTextureArray(const std::vector<Image> &layers);
