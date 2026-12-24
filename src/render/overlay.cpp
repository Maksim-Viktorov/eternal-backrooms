#include <render/overlay.h>

#include <render/shader.h>

#include <stb/stb_easy_font.h>

#include <algorithm>
#include <cmath>

Overlay::Overlay() {
	program_ = LoadShadersFromFile(PROJECT_DIR "/shaders/overlay.vert", PROJECT_DIR "/shaders/overlay.frag");
	viewportLocation_ = glGetUniformLocation(program_, "viewport");
	colourLocation_ = glGetUniformLocation(program_, "colour");
	glGenVertexArrays(1, &vertexArray_);
	glBindVertexArray(vertexArray_);
	glGenBuffers(1, &buffer_);
	glBindBuffer(GL_ARRAY_BUFFER, buffer_);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(glm::vec2), (void *)0);
	glBindVertexArray(0);
}

Overlay::~Overlay() {
	glDeleteBuffers(1, &buffer_);
	glDeleteVertexArrays(1, &vertexArray_);
	glDeleteProgram(program_);
}

void Overlay::add(const std::string &text, Place place, glm::vec4 colour, float size) {
	if (!text.empty() && colour.a > 0.0f) blocks_.push_back(Block{ text, place, colour, size });
}

void Overlay::draw(GLuint target, int width, int height) {
	if (blocks_.empty()) return;
	const float margin = 6.0f * std::max(1.0f, std::round(height / 360.0f));    // from the edges, as for the usual size

	glBindFramebuffer(GL_FRAMEBUFFER, target);
	glViewport(0, 0, width, height);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_CULL_FACE);
	glEnable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glUseProgram(program_);
	glUniform2f(viewportLocation_, (float)width, (float)height);
	glBindVertexArray(vertexArray_);
	glBindBuffer(GL_ARRAY_BUFFER, buffer_);
	auto drawTriangles = [&](glm::vec4 colour) {
		glUniform4fv(colourLocation_, 1, &colour[0]);
		glBufferData(GL_ARRAY_BUFFER, triangles_.size() * sizeof(glm::vec2), triangles_.data(), GL_STREAM_DRAW);
		glDrawArrays(GL_TRIANGLES, 0, (GLsizei)triangles_.size());
	};

	// Blocks in the same corner stack downwards, the first added at the top
	float nextTopLeft = margin, nextTopRight = margin;
	for (const Block &block : blocks_) {
		const float scale = std::max(1.0f, std::round(height / 360.0f * block.size));    // screen pixels to a pixel of the font
		const float padding = 4.0f * scale;
		std::vector<char> text(block.text.begin(), block.text.end());    // stb_easy_font takes a char *
		text.push_back('\0');
		const glm::vec2 size = scale * glm::vec2((float)stb_easy_font_width(text.data()), (float)stb_easy_font_height(text.data()));
		glm::vec2 corner;    // the top left of the text, in pixels from the top left of the screen
		if (block.place == Place::TopLeft) {
			corner = glm::vec2(margin + padding, nextTopLeft + padding);
			nextTopLeft += size.y + 2.0f * padding + margin;
		} else if (block.place == Place::TopRight) {
			corner = glm::vec2(width - margin - padding - size.x, nextTopRight + padding);
			nextTopRight += size.y + 2.0f * padding + margin;
		} else {
			corner = glm::vec2(0.5f * (width - size.x), height - 6.0f * margin - padding - size.y);
		}
		corner = glm::floor(corner);    // whole pixels, so that the letters stay sharp

		// The panel behind the text
		const glm::vec2 low = corner - padding, high = corner + size + padding;
		triangles_ = { low, glm::vec2(high.x, low.y), high, low, high, glm::vec2(low.x, high.y) };
		drawTriangles(glm::vec4(0.0f, 0.0f, 0.0f, 0.6f * block.colour.a));

		// The letters: each quad that stb_easy_font gives (4 vertices of 16 bytes: x, y, z and a colour) as 2 triangles
		quads_.resize(text.size() * 300);
		const int count = stb_easy_font_print(0.0f, 0.0f, text.data(), NULL, quads_.data(), (int)quads_.size());
		triangles_.clear();
		for (int q = 0; q < count; ++q) {
			glm::vec2 v[4];
			for (int k = 0; k < 4; ++k) {
				const float *vertex = (const float *)(quads_.data() + (size_t)(4 * q + k) * 16);
				v[k] = corner + scale * glm::vec2(vertex[0], vertex[1]);
			}
			triangles_.insert(triangles_.end(), { v[0], v[1], v[2], v[0], v[2], v[3] });
		}
		drawTriangles(block.colour);
	}

	glDisable(GL_BLEND);
	glBindVertexArray(0);
	blocks_.clear();
}
