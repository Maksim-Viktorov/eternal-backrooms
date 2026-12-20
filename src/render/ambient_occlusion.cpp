#include <render/ambient_occlusion.h>

#include <render/gl_helpers.h>

#include <cmath>
#include <random>
#include <vector>

static const int kernelSize = 16;    // samples per pixel, as in ssao.frag

const char *OcclusionName(Occlusion occlusion) {
	static const char *names[(int)Occlusion::count] = { "off", "ssao", "gtao" };
	return names[(int)occlusion];
}

AmbientOcclusion::AmbientOcclusion() {
	ssaoProgram_.id = LoadProgram("fullscreen.vert", "ssao.frag");
	ssaoProgram_.projection = glGetUniformLocation(ssaoProgram_.id, "projection");
	ssaoProgram_.viewProjection = glGetUniformLocation(ssaoProgram_.id, "viewProjection");
	ssaoProgram_.inverseViewProjection = glGetUniformLocation(ssaoProgram_.id, "inverseViewProjection");
	ssaoProgram_.cameraPosition = glGetUniformLocation(ssaoProgram_.id, "cameraPosition");
	SetSamplers(ssaoProgram_.id, { "gDepth", "gNormal", "noise" });

	// A fixed seed, so that the picture is the same on every run
	std::mt19937 random(4405);
	std::uniform_real_distribution<float> uniform(0.0f, 1.0f);

	// The samples: directions in the hemisphere around +z, more of them towards +z, as the light they stand for falls
	// on the surface (cosine-weighted: a point picked in the unit disc, lifted onto the hemisphere), and none within
	// 12 degrees of the surface itself. Their lengths grow from 0.1 to 1, so that more of them land near the point,
	// where what hides it matters most (after John Chapman's SSAO tutorial).
	glm::vec3 kernel[kernelSize];
	for (int i = 0; i < kernelSize; ++i) {
		float r = std::sqrt(uniform(random) * 0.96f), angle = 6.2831853f * uniform(random);
		glm::vec3 direction(r * std::cos(angle), r * std::sin(angle), std::sqrt(1.0f - r * r));
		float t = (float)i / kernelSize;
		kernel[i] = direction * (0.1f + 0.9f * t * t);
	}
	glUseProgram(ssaoProgram_.id);
	glUniform3fv(glGetUniformLocation(ssaoProgram_.id, "kernel"), kernelSize, &kernel[0][0]);

	// The noise: 16 random unit vectors, one for each pixel of a 4 x 4 tile, which turn the samples about the normal.
	// None lies within about 25 degrees of an axis, so none is parallel to the normal of a wall, floor or ceiling.
	std::vector<glm::vec3> noise(16);
	for (glm::vec3 &n : noise) {
		bool good = false;
		while (!good) {
			n = glm::vec3(uniform(random), uniform(random), uniform(random)) * 2.0f - 1.0f;
			float length = glm::length(n);
			if (length > 1.0f || length < 0.2f) continue;    // only points inside the ball give evenly spread directions
			n /= length;
			good = std::fabs(n.x) < 0.9f && std::fabs(n.y) < 0.9f && std::fabs(n.z) < 0.9f;
		}
	}
	glGenTextures(1, &noise_);
	glBindTexture(GL_TEXTURE_2D, noise_);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB16F, 4, 4, 0, GL_RGB, GL_FLOAT, noise.data());
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

	gtaoProgram_.id = LoadProgram("fullscreen.vert", "gtao.frag");
	gtaoProgram_.projection = glGetUniformLocation(gtaoProgram_.id, "projection");
	gtaoProgram_.viewRotation = glGetUniformLocation(gtaoProgram_.id, "viewRotation");
	SetSamplers(gtaoProgram_.id, { "gDepth", "gNormal" });

	glGenSamplers(1, &linearSampler_);
	glSamplerParameteri(linearSampler_, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glSamplerParameteri(linearSampler_, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glSamplerParameteri(linearSampler_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glSamplerParameteri(linearSampler_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	blurProgram_ = LoadProgram("fullscreen.vert", "ao_blur.frag");
	SetSamplers(blurProgram_, { "raw" });
	glUseProgram(0);
}

AmbientOcclusion::~AmbientOcclusion() {
	freeTargets();
	glDeleteTextures(1, &noise_);
	glDeleteSamplers(1, &linearSampler_);
	glDeleteProgram(ssaoProgram_.id);
	glDeleteProgram(gtaoProgram_.id);
	glDeleteProgram(blurProgram_);
}

void AmbientOcclusion::freeTargets() {
	glDeleteFramebuffers(1, &rawBuffer_);
	glDeleteFramebuffers(1, &blurredBuffer_);
	glDeleteTextures(1, &raw_);
	glDeleteTextures(1, &blurred_);
	raw_ = rawBuffer_ = blurred_ = blurredBuffer_ = 0;
}

void AmbientOcclusion::resize(int width, int height) {
	freeTargets();
	width_ = width;
	height_ = height;
	raw_ = CreateTarget(GL_RG16F, GL_RG, GL_FLOAT, width, height);
	glGenFramebuffers(1, &rawBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, rawBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, raw_, 0);
	CheckComplete("ambient occlusion");

	// Read with bilinear filtering by the debug view
	blurred_ = CreateTarget(GL_RG16F, GL_RG, GL_FLOAT, width, height);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glGenFramebuffers(1, &blurredBuffer_);
	glBindFramebuffer(GL_FRAMEBUFFER, blurredBuffer_);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, blurred_, 0);
	CheckComplete("blurred ambient occlusion");
}

void AmbientOcclusion::draw(Occlusion method, GLuint gDepth, GLuint gNormal, const glm::mat4 &projection,
	const glm::mat4 &viewProjection, glm::vec3 cameraPosition, int width, int height) {
	// Half size, rounded up, so that every pixel of the G-buffer has one of its own within a pixel
	const int halfWidth = (width + 1) / 2, halfHeight = (height + 1) / 2;
	if (halfWidth != width_ || halfHeight != height_) resize(halfWidth, halfHeight);
	glViewport(0, 0, width_, height_);
	glDisable(GL_DEPTH_TEST);

	if (method == Occlusion::Ssao) {
		glBindFramebuffer(GL_FRAMEBUFFER, rawBuffer_);
		glUseProgram(ssaoProgram_.id);
		const glm::mat4 inverseViewProjection = glm::inverse(viewProjection);
		glUniformMatrix4fv(ssaoProgram_.projection, 1, GL_FALSE, &projection[0][0]);
		glUniformMatrix4fv(ssaoProgram_.viewProjection, 1, GL_FALSE, &viewProjection[0][0]);
		glUniformMatrix4fv(ssaoProgram_.inverseViewProjection, 1, GL_FALSE, &inverseViewProjection[0][0]);
		glUniform3fv(ssaoProgram_.cameraPosition, 1, &cameraPosition[0]);
		BindTexture(0, GL_TEXTURE_2D, gDepth);
		BindTexture(1, GL_TEXTURE_2D, gNormal);
		BindTexture(2, GL_TEXTURE_2D, noise_);
		glDrawArrays(GL_TRIANGLES, 0, 3);
	} else if (method == Occlusion::Gtao) {
		glBindFramebuffer(GL_FRAMEBUFFER, rawBuffer_);
		glUseProgram(gtaoProgram_.id);
		const glm::mat3 viewRotation = glm::mat3(glm::inverse(projection) * viewProjection);    // of the view matrix
		glUniformMatrix4fv(gtaoProgram_.projection, 1, GL_FALSE, &projection[0][0]);
		glUniformMatrix3fv(gtaoProgram_.viewRotation, 1, GL_FALSE, &viewRotation[0][0]);
		BindTexture(0, GL_TEXTURE_2D, gDepth);
		BindTexture(1, GL_TEXTURE_2D, gNormal);
		glBindSampler(0, linearSampler_);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		glBindSampler(0, 0);
	}

	glBindFramebuffer(GL_FRAMEBUFFER, blurredBuffer_);
	glUseProgram(blurProgram_);
	BindTexture(0, GL_TEXTURE_2D, raw_);
	glDrawArrays(GL_TRIANGLES, 0, 3);
}
