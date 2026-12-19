#include <render/renderer.h>

#include <render/shader.h>
#include <render/texture.h>
#include <world/world.h>

#include <glm/gtc/matrix_transform.hpp>

#include <iostream>
#include <string>
#include <vector>

// How bright the picture is made before tone mapping
static const float exposure = 1.8f;

// The light a ceiling panel gives off at full brightness: a warm white fluorescent tube, as radiance.
// A panel of 0.78 square metres then lights the floor 2.7 m below it with an irradiance of 1.
static const glm::vec3 panelLight = glm::vec3(1.0f, 0.95f, 0.80f) * 9.3f;

// The flashlight: a slightly cool white, to stand out against the warm panels, as intensity (irradiance at 1 m).
// It sits 0.2 m to the right of the eye, so that its shadows show instead of hiding right behind what casts them.
static const glm::vec3 flashlightLight = glm::vec3(0.9f, 0.95f, 1.0f) * 18.0f;
static const float flashlightOffset = 0.2f;              // metres to the right of the eye
static const float flashlightConeDegrees = 26.0f;        // half-angle of the beam's outer edge
static const float flashlightNear = 0.1f, flashlightFar = 30.0f;    // metres: what its shadow map covers

// Light that bounces between the walls, floor and ceiling, as irradiance, where all the panels around are on.
// Each cell gets a share of it, from the light grid; the ray-traced light will replace this stand-in.
static const glm::vec3 bounceLight = glm::vec3(0.8f, 0.75f, 0.6f);

const char *ViewName(View view) {
	static const char *names[(int)View::count] = { "final", "albedo", "normals", "roughness", "emission", "depth", "shadows", "map" };
	return names[(int)view];
}

static GLuint LoadProgram(const char *vertexFile, const char *fragmentFile) {
	std::string folder = PROJECT_DIR "/shaders/";
	return LoadShadersFromFile((folder + vertexFile).c_str(), (folder + fragmentFile).c_str());
}

// Tell a program which texture unit each of its samplers reads
static void SetSamplers(GLuint program, const std::vector<const char *> &names) {
	glUseProgram(program);
	for (size_t unit = 0; unit < names.size(); ++unit) glUniform1i(glGetUniformLocation(program, names[unit]), (GLint)unit);
}

static void BindTexture(int unit, GLenum target, GLuint texture) {
	glActiveTexture(GL_TEXTURE0 + unit);
	glBindTexture(target, texture);
}

// A texture to draw into, one texel per pixel, read back without filtering
static GLuint CreateTarget(GLenum internalFormat, GLenum format, GLenum type, int width, int height) {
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

static void CheckComplete(const char *name) {
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		std::cerr << "The " << name << " frame buffer is not complete." << std::endl;
	}
}

Renderer::Renderer() {
	// The materials, one texture array layer each, in the order of the Material list (world/chunk_mesh.h)
	const int textureSize = 1024;
	std::vector<Image> layers(materialCount);
	layers[Wallpaper] = MakeWallpaper(textureSize);
	layers[Carpet] = LoadImage(PROJECT_DIR "/assets/textures/carpet.jpg", textureSize);
	layers[CeilingTiles] = LoadImage(PROJECT_DIR "/assets/textures/ceiling_tiles.jpg", textureSize);
	layers[PanelDiffuser] = MakePanel(textureSize);
	layers[Concrete] = LoadImage(PROJECT_DIR "/assets/textures/concrete.jpg", textureSize);
	layers[PoolTiles] = MakePoolTiles(textureSize);
	materials_ = CreateTextureArray(layers);

	gBufferProgram_.id = LoadProgram("gbuffer.vert", "gbuffer.frag");
	gBufferProgram_.viewProjection = glGetUniformLocation(gBufferProgram_.id, "viewProjection");
	gBufferProgram_.chunkOffset = glGetUniformLocation(gBufferProgram_.id, "chunkOffset");
	gBufferProgram_.gridCorner = glGetUniformLocation(gBufferProgram_.id, "gridCorner");
	gBufferProgram_.panelLight = glGetUniformLocation(gBufferProgram_.id, "panelLight");
	SetSamplers(gBufferProgram_.id, { "materials", "lightGrid" });

	lightingProgram_.id = LoadProgram("fullscreen.vert", "lighting.frag");
	lightingProgram_.inverseViewProjection = glGetUniformLocation(lightingProgram_.id, "inverseViewProjection");
	lightingProgram_.cameraPosition = glGetUniformLocation(lightingProgram_.id, "cameraPosition");
	lightingProgram_.gridCorner = glGetUniformLocation(lightingProgram_.id, "gridCorner");
	lightingProgram_.panelLight = glGetUniformLocation(lightingProgram_.id, "panelLight");
	lightingProgram_.bounceLight = glGetUniformLocation(lightingProgram_.id, "bounceLight");
	lightingProgram_.flashlightLight = glGetUniformLocation(lightingProgram_.id, "flashlightLight");
	lightingProgram_.flashlightPosition = glGetUniformLocation(lightingProgram_.id, "flashlightPosition");
	lightingProgram_.flashlightDirection = glGetUniformLocation(lightingProgram_.id, "flashlightDirection");
	lightingProgram_.flashlightViewProjection = glGetUniformLocation(lightingProgram_.id, "flashlightViewProjection");
	SetSamplers(lightingProgram_.id, { "gAlbedo", "gNormal", "gEmission", "gDepth", "lightGrid", "flashlightShadow", "panelShadows" });

	toneMapProgram_.id = LoadProgram("fullscreen.vert", "tonemap.frag");
	toneMapProgram_.exposure = glGetUniformLocation(toneMapProgram_.id, "exposure");
	SetSamplers(toneMapProgram_.id, { "hdr" });

	mapProgram_.id = LoadProgram("map.vert", "map.frag");
	mapProgram_.viewProjection = glGetUniformLocation(mapProgram_.id, "viewProjection");
	mapProgram_.chunkOffset = glGetUniformLocation(mapProgram_.id, "chunkOffset");
	mapProgram_.zoneTint = glGetUniformLocation(mapProgram_.id, "zoneTint");
	mapProgram_.chunkShade = glGetUniformLocation(mapProgram_.id, "chunkShade");
	mapProgram_.playerPosition = glGetUniformLocation(mapProgram_.id, "playerPosition");
	SetSamplers(mapProgram_.id, { "materials" });

	debugProgram_.id = LoadProgram("fullscreen.vert", "debug.frag");
	debugProgram_.view = glGetUniformLocation(debugProgram_.id, "view");
	debugProgram_.inverseViewProjection = glGetUniformLocation(debugProgram_.id, "inverseViewProjection");
	debugProgram_.cameraPosition = glGetUniformLocation(debugProgram_.id, "cameraPosition");
	debugProgram_.flashlightDrawn = glGetUniformLocation(debugProgram_.id, "flashlightDrawn");
	debugProgram_.panelSlotsDrawn = glGetUniformLocation(debugProgram_.id, "panelSlotsDrawn");
	SetSamplers(debugProgram_.id, { "gAlbedo", "gNormal", "gEmission", "gDepth", "flashlightDepth", "panelDepths" });

	// A sampler object's settings replace those of the texture bound to the same unit, while it is bound there
	glGenSamplers(1, &rawDepthSampler_);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_COMPARE_MODE, GL_NONE);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glSamplerParameteri(rawDepthSampler_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	glGenVertexArrays(1, &emptyVertexArray_);
	glUseProgram(0);
}

Renderer::~Renderer() {
	freeTargets();
	glDeleteVertexArrays(1, &emptyVertexArray_);
	glDeleteSamplers(1, &rawDepthSampler_);
	glDeleteTextures(1, &materials_);
	glDeleteProgram(gBufferProgram_.id);
	glDeleteProgram(lightingProgram_.id);
	glDeleteProgram(toneMapProgram_.id);
	glDeleteProgram(mapProgram_.id);
	glDeleteProgram(debugProgram_.id);
}

void Renderer::freeTargets() {
	glDeleteFramebuffers(1, &gBuffer_);
	glDeleteFramebuffers(1, &hdrBuffer_);
	const GLuint textures[] = { gAlbedo_, gNormal_, gEmission_, gDepth_, hdrColour_ };
	glDeleteTextures(5, textures);
	gBuffer_ = hdrBuffer_ = gAlbedo_ = gNormal_ = gEmission_ = gDepth_ = hdrColour_ = 0;
}

void Renderer::resize(int width, int height) {
	freeTargets();
	width_ = width;
	height_ = height;

	// Albedo in sRGB keeps its precision in the darks; normals and emitted light need more than 8 bits
	gAlbedo_ = CreateTarget(GL_SRGB8_ALPHA8, GL_RGBA, GL_UNSIGNED_BYTE, width, height);
	gNormal_ = CreateTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, width, height);
	gEmission_ = CreateTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, width, height);
	gDepth_ = CreateTarget(GL_DEPTH_COMPONENT24, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, width, height);
	glGenFramebuffers(1, &gBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, gBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gAlbedo_, 0);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, gNormal_, 0);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT2, GL_TEXTURE_2D, gEmission_, 0);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, gDepth_, 0);
	const GLenum buffers[3] = { GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2 };
	glDrawBuffers(3, buffers);
	CheckComplete("G-buffer");

	hdrColour_ = CreateTarget(GL_RGBA16F, GL_RGBA, GL_FLOAT, width, height);
	glGenFramebuffers(1, &hdrBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, hdrBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrColour_, 0);
	CheckComplete("HDR");
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void Renderer::render(const World &world, const Camera &camera, float time, const RenderSettings &settings,
	GLuint target, int width, int height) {
	if (width != width_ || height != height_) resize(width, height);
	const glm::mat4 viewProjection = camera.projectionMatrix((float)width / height) * camera.viewMatrix();

	// The panels around the camera, as they shine now, with the shadow maps of the nearest ones
	timers_.begin(GpuTimers::Shadows);
	shadows_.updatePanels(world, camera.position);
	lightGrid_.update(world, shadows_, camera.position, time);
	const glm::ivec2 gridCorner = lightGrid_.corner();

	// The flashlight, and its shadow map, seen from the light looking where the camera looks
	const glm::vec3 forward = camera.forward(), right = camera.right();
	const glm::vec3 flashlightPosition = camera.position + right * flashlightOffset;
	const glm::mat4 flashlightViewProjection =
		glm::perspective(glm::radians(2.0f * flashlightConeDegrees + 4.0f), 1.0f, flashlightNear, flashlightFar)
		* glm::lookAt(flashlightPosition, flashlightPosition + forward, glm::cross(right, forward));
	if (settings.flashlight) shadows_.drawFlashlight(world, flashlightViewProjection);
	timers_.end();

	// 1. The G-buffer
	timers_.begin(GpuTimers::GBuffer);
	glBindFramebuffer(GL_FRAMEBUFFER, gBuffer_);
	glViewport(0, 0, width, height);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glEnable(GL_FRAMEBUFFER_SRGB);    // the albedo target is sRGB: colours written to it are encoded, and decoded when read
	glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glUseProgram(gBufferProgram_.id);
	glUniformMatrix4fv(gBufferProgram_.viewProjection, 1, GL_FALSE, &viewProjection[0][0]);
	glUniform2iv(gBufferProgram_.gridCorner, 1, &gridCorner[0]);
	glUniform3fv(gBufferProgram_.panelLight, 1, &panelLight[0]);
	BindTexture(0, GL_TEXTURE_2D_ARRAY, materials_);
	BindTexture(1, GL_TEXTURE_2D, lightGrid_.texture());
	world.draw(viewProjection, gBufferProgram_.chunkOffset, -1, -1);
	glDisable(GL_FRAMEBUFFER_SRGB);
	timers_.end();

	// 2. Lighting: one triangle over the whole screen, into the HDR target
	timers_.begin(GpuTimers::Lighting);
	glBindFramebuffer(GL_FRAMEBUFFER, hdrBuffer_);
	glDisable(GL_DEPTH_TEST);
	glUseProgram(lightingProgram_.id);
	const glm::mat4 inverseViewProjection = glm::inverse(viewProjection);
	glUniformMatrix4fv(lightingProgram_.inverseViewProjection, 1, GL_FALSE, &inverseViewProjection[0][0]);
	glUniform3fv(lightingProgram_.cameraPosition, 1, &camera.position[0]);
	glUniform2iv(lightingProgram_.gridCorner, 1, &gridCorner[0]);
	glUniform3fv(lightingProgram_.panelLight, 1, &panelLight[0]);
	glUniform3fv(lightingProgram_.bounceLight, 1, &bounceLight[0]);
	const glm::vec3 flashlight = settings.flashlight ? flashlightLight : glm::vec3(0.0f);
	glUniform3fv(lightingProgram_.flashlightLight, 1, &flashlight[0]);
	glUniform3fv(lightingProgram_.flashlightPosition, 1, &flashlightPosition[0]);
	glUniform3fv(lightingProgram_.flashlightDirection, 1, &forward[0]);
	glUniformMatrix4fv(lightingProgram_.flashlightViewProjection, 1, GL_FALSE, &flashlightViewProjection[0][0]);
	BindTexture(0, GL_TEXTURE_2D, gAlbedo_);
	BindTexture(1, GL_TEXTURE_2D, gNormal_);
	BindTexture(2, GL_TEXTURE_2D, gEmission_);
	BindTexture(3, GL_TEXTURE_2D, gDepth_);
	BindTexture(4, GL_TEXTURE_2D, lightGrid_.texture());
	BindTexture(5, GL_TEXTURE_2D, shadows_.flashlightMap());
	BindTexture(6, GL_TEXTURE_2D_ARRAY, shadows_.panelMaps());
	glBindVertexArray(emptyVertexArray_);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	timers_.end();

	// 3. Tone mapping, into the target
	timers_.begin(GpuTimers::ToneMapping);
	glBindFramebuffer(GL_FRAMEBUFFER, target);
	glUseProgram(toneMapProgram_.id);
	glUniform1f(toneMapProgram_.exposure, exposure);
	BindTexture(0, GL_TEXTURE_2D, hdrColour_);
	glDrawArrays(GL_TRIANGLES, 0, 3);
	timers_.end();
	timers_.endFrame();

	// 4. A debug view, over the picture
	if (settings.view != View::Final) {
		glUseProgram(debugProgram_.id);
		glUniform1i(debugProgram_.view, (GLint)settings.view);
		glUniformMatrix4fv(debugProgram_.inverseViewProjection, 1, GL_FALSE, &inverseViewProjection[0][0]);
		glUniform3fv(debugProgram_.cameraPosition, 1, &camera.position[0]);
		glUniform1i(debugProgram_.flashlightDrawn, settings.flashlight ? 1 : 0);
		glUniform1i(debugProgram_.panelSlotsDrawn, (GLint)shadows_.drawnSlots());
		BindTexture(0, GL_TEXTURE_2D, gAlbedo_);
		BindTexture(1, GL_TEXTURE_2D, gNormal_);
		BindTexture(2, GL_TEXTURE_2D, gEmission_);
		BindTexture(3, GL_TEXTURE_2D, gDepth_);
		BindTexture(4, GL_TEXTURE_2D, shadows_.flashlightMap());
		BindTexture(5, GL_TEXTURE_2D_ARRAY, shadows_.panelMaps());
		glBindSampler(4, rawDepthSampler_);
		glBindSampler(5, rawDepthSampler_);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		glBindSampler(4, 0);
		glBindSampler(5, 0);
	}

	glBindVertexArray(0);
	glEnable(GL_DEPTH_TEST);
}

void Renderer::renderMap(const World &world, const Camera &camera, GLuint target, int width, int height) {
	glBindFramebuffer(GL_FRAMEBUFFER, target);
	glViewport(0, 0, width, height);
	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);
	glClearColor(0.513f, 0.470f, 0.326f, 1.0f);    // the haze of the lit view, gamma-encoded
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

	// Straight down from 100 m above the player, without perspective, north (-z) at the top:
	// 280 m from top to bottom, so all 7 x 7 chunks that can be loaded fit in
	const float aspect = (float)width / height;
	const glm::vec3 above = camera.position + glm::vec3(0.0f, 100.0f, 0.0f);
	const glm::mat4 view = glm::lookAt(above, camera.position, glm::vec3(0.0f, 0.0f, -1.0f));
	const glm::mat4 viewProjection = glm::ortho(-140.0f * aspect, 140.0f * aspect, -140.0f, 140.0f, 1.0f, 200.0f) * view;

	glUseProgram(mapProgram_.id);
	glUniformMatrix4fv(mapProgram_.viewProjection, 1, GL_FALSE, &viewProjection[0][0]);
	glUniform3fv(mapProgram_.playerPosition, 1, &camera.position[0]);
	BindTexture(0, GL_TEXTURE_2D_ARRAY, materials_);
	world.draw(viewProjection, mapProgram_.chunkOffset, mapProgram_.zoneTint, mapProgram_.chunkShade);
}
