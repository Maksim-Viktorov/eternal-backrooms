#include <render/shadows.h>

#include <render/shader.h>
#include <world/hash.h>
#include <world/world.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <vector>

// Where a panel's light comes from in its cell, as in the lighting pass: the middle of the panel, 1 cm below the ceiling
static const glm::vec3 panelInCell = glm::vec3(1.25f, 2.69f, 0.9375f);
static const float panelNear = 0.05f, panelFar = 7.5f;    // metres: a panel lights nothing further than 7 m away

// The faces of a panel's map: where each one looks, and which way is up in it. lighting.frag has the same table.
static const glm::vec3 faceForward[Shadows::panelFaces] = {
	glm::vec3(0, -1, 0), glm::vec3(1, 0, 0), glm::vec3(-1, 0, 0), glm::vec3(0, 0, 1), glm::vec3(0, 0, -1) };
static const glm::vec3 faceUp[Shadows::panelFaces] = {
	glm::vec3(0, 0, -1), glm::vec3(0, 1, 0), glm::vec3(0, 1, 0), glm::vec3(0, 1, 0), glm::vec3(0, 1, 0) };

glm::mat4 Shadows::PanelFaceViewProjection(glm::vec3 light, int face) {
	return glm::perspective(glm::radians(90.0f), 1.0f, panelNear, panelFar)
		* glm::lookAt(light, light + faceForward[face], faceUp[face]);
}

// A depth texture (or texture array) read with comparison: the GPU compares a point's depth with the map's, and with
// linear filtering it blends four such comparisons, which already softens the shadow's edge a little
static void SetUpComparison(GLenum target) {
	glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(target, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(target, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(target, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
	glTexParameteri(target, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
}

Shadows::Shadows() {
	program_ = LoadShadersFromFile(PROJECT_DIR "/shaders/shadow.vert", PROJECT_DIR "/shaders/shadow.frag");
	lightViewProjectionLocation_ = glGetUniformLocation(program_, "lightViewProjection");
	chunkOffsetLocation_ = glGetUniformLocation(program_, "chunkOffset");

	glGenTextures(1, &flashlightDepth_);
	glBindTexture(GL_TEXTURE_2D, flashlightDepth_);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, flashlightSize, flashlightSize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL);
	SetUpComparison(GL_TEXTURE_2D);

	glGenFramebuffers(1, &flashlightBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, flashlightBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, flashlightDepth_, 0);
	glDrawBuffer(GL_NONE);    // depth only
	glReadBuffer(GL_NONE);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		std::cerr << "The flashlight's shadow frame buffer is not complete." << std::endl;
	}

	// The panels' maps: 16-bit depth is plenty within 7.5 m. Each face is attached in turn when it is drawn.
	glGenTextures(1, &panelDepth_);
	glBindTexture(GL_TEXTURE_2D_ARRAY, panelDepth_);
	glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, GL_DEPTH_COMPONENT16, panelSize, panelSize, panelSlots * panelFaces, 0,
		GL_DEPTH_COMPONENT, GL_UNSIGNED_SHORT, NULL);
	SetUpComparison(GL_TEXTURE_2D_ARRAY);
	glGenFramebuffers(1, &panelBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, panelBuffer_);
	glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, panelDepth_, 0, 0);
	glDrawBuffer(GL_NONE);
	glReadBuffer(GL_NONE);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		std::cerr << "The panels' shadow frame buffer is not complete." << std::endl;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

Shadows::~Shadows() {
	glDeleteFramebuffers(1, &flashlightBuffer_);
	glDeleteTextures(1, &flashlightDepth_);
	glDeleteFramebuffers(1, &panelBuffer_);
	glDeleteTextures(1, &panelDepth_);
	glDeleteProgram(program_);
}

void Shadows::drawFlashlight(const World &world, const glm::mat4 &lightViewProjection, const std::function<void()> &drawMore) {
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
	drawMore();
	glCullFace(GL_BACK);
}

void Shadows::clearFlashlight() {
	glBindFramebuffer(GL_FRAMEBUFFER, flashlightBuffer_);
	glClear(GL_DEPTH_BUFFER_BIT);
}

void Shadows::updatePanels(const World &world, glm::vec3 centre) {
	// A new maze has new walls: every map must be drawn again
	if (world.seed() != seed_) {
		seed_ = world.seed();
		for (Slot &slot : slots_) slot = Slot();
		slotOfCell_.clear();
	}

	// The lit panels within 4 cells of the centre, nearest first (a flickering one counts as lit)
	const ChunkCoord origin = world.origin();
	const glm::ivec2 centreCell((int)std::floor(centre.x / cellSize), (int)std::floor(centre.z / cellSize));
	struct Candidate { float distance2; int64_t cellX, cellZ; };
	std::vector<Candidate> candidates;
	for (int dz = -4; dz <= 4; ++dz) {
		for (int dx = -4; dx <= 4; ++dx) {
			const glm::ivec2 cell = centreCell + glm::ivec2(dx, dz);
			const int64_t chunkX = FloorDiv(cell.x, chunkCells), chunkZ = FloorDiv(cell.y, chunkCells);
			const ChunkLayout *layout = world.layoutAt(ChunkCoord{ origin.x + chunkX, origin.z + chunkZ });
			if (layout == NULL) continue;
			const Light light = layout->light[cell.y - chunkZ * chunkCells][cell.x - chunkX * chunkCells];
			if (light != Light::On && light != Light::Flickering) continue;
			const glm::vec3 position = glm::vec3(cell.x * cellSize, 0.0f, cell.y * cellSize) + panelInCell;
			const glm::vec3 offset = position - centre;
			candidates.push_back({ glm::dot(offset, offset), (origin.x * chunkCells) + cell.x, (origin.z * chunkCells) + cell.y });
		}
	}
	std::sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) { return a.distance2 < b.distance2; });
	if (candidates.size() > (size_t)panelSlots) candidates.resize(panelSlots);

	// Free the slots of panels that are no longer among the nearest, and give the free slots to newcomers
	for (int s = 0; s < panelSlots; ++s) {
		if (!slots_[s].used) continue;
		bool kept = std::any_of(candidates.begin(), candidates.end(), [&](const Candidate &c) { return c.cellX == slots_[s].cellX && c.cellZ == slots_[s].cellZ; });
		if (!kept) {
			slotOfCell_.erase(std::make_pair(slots_[s].cellX, slots_[s].cellZ));
			slots_[s] = Slot();
		}
	}
	for (const Candidate &c : candidates) {
		if (slotOfCell_.count(std::make_pair(c.cellX, c.cellZ)) > 0) continue;
		for (int s = 0; s < panelSlots; ++s) {
			if (slots_[s].used) continue;
			slots_[s].used = true;
			slots_[s].drawn = false;
			slots_[s].cellX = c.cellX;
			slots_[s].cellZ = c.cellZ;
			slotOfCell_[std::make_pair(c.cellX, c.cellZ)] = s;
			break;
		}
	}

	// Draw a few of the maps still missing, the nearest panels' first
	int draws = 0;
	for (const Candidate &c : candidates) {
		int s = slotOfCell_.at(std::make_pair(c.cellX, c.cellZ));
		if (slots_[s].drawn) continue;
		drawPanel(world, s);
		if (++draws == panelDrawsPerFrame) break;
	}
}

void Shadows::drawPanel(const World &world, int slot) {
	const ChunkCoord origin = world.origin();
	const glm::vec3 light = glm::vec3((float)(slots_[slot].cellX - origin.x * chunkCells) * cellSize, 0.0f,
		(float)(slots_[slot].cellZ - origin.z * chunkCells) * cellSize) + panelInCell;
	glBindFramebuffer(GL_FRAMEBUFFER, panelBuffer_);
	glViewport(0, 0, panelSize, panelSize);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glCullFace(GL_FRONT);    // as for the flashlight: the far sides of walls and pillars, so no surface shadows itself
	glUseProgram(program_);
	for (int face = 0; face < panelFaces; ++face) {
		glFramebufferTextureLayer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, panelDepth_, 0, slot * panelFaces + face);
		glClear(GL_DEPTH_BUFFER_BIT);
		const glm::mat4 viewProjection = PanelFaceViewProjection(light, face);
		glUniformMatrix4fv(lightViewProjectionLocation_, 1, GL_FALSE, &viewProjection[0][0]);
		world.draw(viewProjection, chunkOffsetLocation_, -1, -1);
	}
	glCullFace(GL_BACK);
	slots_[slot].drawn = true;
}

uint32_t Shadows::drawnSlots() const {
	uint32_t bits = 0;
	for (int s = 0; s < panelSlots; ++s) {
		if (slots_[s].drawn) bits |= 1u << s;
	}
	return bits;
}

int Shadows::panelSlot(const World &world, glm::ivec2 cell) const {
	const ChunkCoord origin = world.origin();
	auto it = slotOfCell_.find(std::make_pair(origin.x * chunkCells + cell.x, origin.z * chunkCells + cell.y));
	if (it == slotOfCell_.end() || !slots_[it->second].drawn) return -1;
	return it->second;
}
