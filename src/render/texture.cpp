#include <render/texture.h>
#include <world/hash.h>

#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#include <glm/glm.hpp>
#include <cmath>
#include <cstring>
#include <iostream>

// Anisotropic filtering is an extension in OpenGL 3.3 (core only from 4.6), so its constants may be missing
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

static Image Blank(int size) {
	Image image;
	image.width = size;
	image.height = size;
	image.pixels.resize(size * size * 4);
	return image;
}

// Set one pixel from a colour with channels in 0..1 (sRGB, as stored)
static void SetPixel(Image &image, int x, int y, glm::vec3 c) {
	uint8_t *p = &image.pixels[(y * image.width + x) * 4];
	for (int k = 0; k < 3; ++k) p[k] = (uint8_t)std::lround(glm::clamp(c[k], 0.0f, 1.0f) * 255.0f);
	p[3] = 255;
}

Image LoadImage(const std::string &path, int size) {
	int width = 0, height = 0, channels = 0;
	uint8_t *data = stbi_load(path.c_str(), &width, &height, &channels, 4);
	if (data != NULL && width == size && height == size) {
		Image image;
		image.width = width;
		image.height = height;
		image.pixels.assign(data, data + width * height * 4);
		stbi_image_free(data);
		return image;
	}
	std::cerr << "Warning: could not load " << path;
	if (data != NULL) std::cerr << " as a " << size << " x " << size << " image (it is " << width << " x " << height << ")";
	std::cerr << ", so it is drawn as a magenta checkerboard" << std::endl;
	if (data != NULL) stbi_image_free(data);

	Image image = Blank(size);
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			bool magenta = ((x * 8 / size) + (y * 8 / size)) % 2 == 0;
			SetPixel(image, x, y, magenta ? glm::vec3(1.0f, 0.0f, 1.0f) : glm::vec3(0.0f));
		}
	}
	return image;
}

// Value noise that repeats seamlessly over the image: random values on a cellsX x cellsY lattice that wraps
// around at the edges, blended smoothly. u and v run over 0..1 across the image. Returns a value in [0, 1).
static float TiledNoise(float u, float v, int cellsX, int cellsY, uint64_t seed) {
	float x = u * cellsX, y = v * cellsY;
	int x0 = (int)std::floor(x), y0 = (int)std::floor(y);
	float fx = x - x0, fy = y - y0;
	fx = fx * fx * (3.0f - 2.0f * fx);
	fy = fy * fy * (3.0f - 2.0f * fy);
	auto value = [&](int i, int j) {
		i = ((i % cellsX) + cellsX) % cellsX;
		j = ((j % cellsY) + cellsY) % cellsY;
		return HashToUnit(Hash(seed, i, j, Purpose::Pattern));
	};
	float top = glm::mix(value(x0, y0), value(x0 + 1, y0), fx);
	float bottom = glm::mix(value(x0, y0 + 1), value(x0 + 1, y0 + 1), fx);
	return glm::mix(top, bottom, fy);
}

// One random value in [0, 1) per pixel, for fine grain
static float Grain(int x, int y, uint64_t seed) {
	return HashToUnit(Hash(seed, x, y, Purpose::Pattern));
}

// 0 where d < edge - width, 1 where d > edge + width, smooth in between: an edge that does not alias
static float SoftStep(float edge, float width, float d) {
	return glm::smoothstep(edge - width, edge + width, d);
}

Image MakeWallpaper(int size) {
	// The image covers 1.25 m of wall, with 8 columns of pattern, each 15.6 cm wide:
	// a pair of thin lines, and a column of small diamonds that drops by half a step in every other column.
	Image image = Blank(size);
	const glm::vec3 paper(0.78f, 0.71f, 0.43f);    // pale mustard, sRGB
	const float column = size / 8.0f;               // pixels per column
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			float u = (float)x / size, v = (float)y / size;
			int k = (int)(x / column);
			float cx = x - k * column;    // 0..column across the column

			// Thin darker lines near the left of each column
			float line = 0.0f;
			for (float at : { 0.08f * column, 0.14f * column }) line = glm::max(line, 1.0f - SoftStep(1.0f, 0.6f, std::abs(cx - at)));

			// A diamond every column-width down, outlined, its middle a little lighter
			float step = column;
			float dropY = (k % 2) * step * 0.5f;
			float dy = std::fmod(y - dropY + 2.0f * size, step) - 0.5f * step;
			float dx = cx - 0.62f * column;
			float d = std::abs(dx) / (0.10f * column) + std::abs(dy) / (0.16f * column);    // 1 on the diamond's edge
			float outline = 1.0f - SoftStep(0.09f, 0.04f, std::abs(d - 1.0f));
			float inside = 1.0f - SoftStep(1.0f, 0.05f, d);

			// Paper: fine grain, vertical fibres and slow blotches where it has faded or darkened
			float grain = Grain(x, y, 11) - 0.5f;
			float fibres = TiledNoise(u, v, 256, 16, 12) - 0.5f;
			float blotch = (TiledNoise(u, v, 4, 4, 13) - 0.5f) + 0.5f * (TiledNoise(u, v, 8, 8, 14) - 0.5f);

			float shade = 1.0f - 0.07f * line - 0.08f * outline + 0.03f * inside;
			shade *= 1.0f + 0.025f * grain + 0.03f * fibres + 0.10f * blotch;
			glm::vec3 c = paper * shade;
			c.b *= 1.0f + 0.15f * blotch;    // darker blotches turn a little browner
			SetPixel(image, x, y, c);
		}
	}
	return image;
}

Image MakePoolTiles(int size) {
	// 8 x 8 glazed tiles, each 15.6 cm on 1.25 m, with grout centred on the tile edges so the image repeats
	Image image = Blank(size);
	const float tile = size / 8.0f;
	const float grout = 3.0f;    // half the grout's width, in pixels
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			int i = (int)(x / tile), j = (int)(y / tile);
			float tx = x + 0.5f - i * tile, ty = y + 0.5f - j * tile;
			float edge = glm::min(glm::min(tx, tile - tx), glm::min(ty, tile - ty));    // pixels to the nearest tile edge
			float tint = 1.0f + 0.04f * (HashToUnit(Hash(21, i, j, Purpose::Pattern)) - 0.5f);
			glm::vec3 glaze = glm::vec3(0.91f, 0.93f, 0.92f) * tint * (0.94f + 0.06f * SoftStep(grout + 2.0f, 1.5f, edge));
			glm::vec3 mortar = glm::vec3(0.60f, 0.61f, 0.58f) * (0.95f + 0.1f * Grain(x, y, 22));
			glm::vec3 c = glm::mix(mortar, glaze, SoftStep(grout, 0.7f, edge));
			c *= 1.0f + 0.015f * (Grain(x, y, 23) - 0.5f);
			SetPixel(image, x, y, c);
		}
	}
	return image;
}

Image MakePanel(int size) {
	// A 1.25 m x 0.625 m panel, squeezed into a square image: u runs along its length, v across it.
	// A 2.5 cm metal frame round a diffuser with a grid of small prisms.
	Image image = Blank(size);
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			float u = (x + 0.5f) / size, v = (y + 0.5f) / size;
			float frameU = glm::min(u, 1.0f - u) * 1.25f, frameV = glm::min(v, 1.0f - v) * 0.625f;    // metres to the edge
			float toEdge = glm::min(frameU, frameV);
			float prisms = std::abs(std::fmod(u * 1.25f * 100.0f, 1.0f) - 0.5f) + std::abs(std::fmod(v * 0.625f * 100.0f, 1.0f) - 0.5f);
			glm::vec3 diffuser = glm::vec3(0.95f, 0.95f, 0.93f) * (0.97f + 0.03f * prisms);
			glm::vec3 metal = glm::vec3(0.80f, 0.80f, 0.78f);
			glm::vec3 c = glm::mix(metal, diffuser, SoftStep(0.025f, 0.001f, toEdge));
			c *= 0.97f + 0.06f * (TiledNoise(u, v, 6, 3, 31) - 0.5f);
			SetPixel(image, x, y, c);
		}
	}
	return image;
}

Image MakeSolid(int size, glm::vec3 colour) {
	Image image = Blank(size);
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) SetPixel(image, x, y, colour);
	}
	return image;
}

// Whether the driver offers an OpenGL extension
static bool HasExtension(const char *name) {
	GLint count = 0;
	glGetIntegerv(GL_NUM_EXTENSIONS, &count);
	for (GLint i = 0; i < count; ++i) {
		const char *extension = (const char *)glGetStringi(GL_EXTENSIONS, i);
		if (extension != NULL && std::strcmp(extension, name) == 0) return true;
	}
	return false;
}

GLuint CreateTextureArray(const std::vector<Image> &layers) {
	const int size = layers[0].width;
	GLuint texture;
	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D_ARRAY, texture);
	glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_SRGB8_ALPHA8, size, size, (GLsizei)layers.size(), 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	for (size_t i = 0; i < layers.size(); ++i) {
		glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, 0, 0, (GLint)i, size, size, 1, GL_RGBA, GL_UNSIGNED_BYTE, layers[i].pixels.data());
	}
	glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

	// Anisotropic filtering keeps the carpet sharp when seen at a grazing angle
	if (HasExtension("GL_EXT_texture_filter_anisotropic") || HasExtension("GL_ARB_texture_filter_anisotropic")) {
		float most = 1.0f;
		glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &most);
		glTexParameterf(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT, glm::min(8.0f, most));
	}
	return texture;
}
