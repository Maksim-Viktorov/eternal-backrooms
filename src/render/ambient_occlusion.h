#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

// The ways of finding ambient occlusion (key 1)
enum class Occlusion { Off, Ssao, Gtao, count };
const char *OcclusionName(Occlusion occlusion);    // as --ao takes it: "off", "ssao", "gtao"

// Ambient occlusion: how much of the light that arrives from all around (the bounced light) still reaches each pixel,
// judged from the depth buffer alone. Corners, the feet of walls and the floor round a pillar see less of the room
// around them, so they get less of that light. It is found at half resolution, which is four times cheaper and looks
// the same once blurred, and the blur does not cross depth edges. Two methods, to compare: SSAO tests points in a
// hemisphere around each pixel (ssao.frag); GTAO finds the horizons around it and integrates exactly (gtao.frag).
class AmbientOcclusion {
public:
	AmbientOcclusion();     // needs an OpenGL context
	~AmbientOcclusion();
	AmbientOcclusion(const AmbientOcclusion &) = delete;
	AmbientOcclusion &operator=(const AmbientOcclusion &) = delete;

	// Find the occlusion of the G-buffer's pixels (its depth and normal textures, width x height pixels), seen from
	// cameraPosition through projection and viewProjection. Needs the empty vertex array bound.
	void draw(Occlusion method, GLuint gDepth, GLuint gNormal, const glm::mat4 &projection,
		const glm::mat4 &viewProjection, glm::vec3 cameraPosition, int width, int height);

	// Half the G-buffer's size, RG16F: R how open each pixel is (1 open, 0 hidden), G its distance from the camera in
	// metres, for the blur and for the lighting pass, which upsamples it without crossing edges either
	GLuint texture() const { return blurred_; }

private:
	void resize(int width, int height);    // of the half-size targets
	void freeTargets();

	int width_ = 0, height_ = 0;
	GLuint raw_ = 0, rawBuffer_ = 0;            // the occlusion before the blur
	GLuint blurred_ = 0, blurredBuffer_ = 0;    // and after
	GLuint noise_ = 0;                          // 4 x 4 random directions
	GLuint linearSampler_ = 0;                  // reads the depth buffer with bilinear filtering, for GTAO

	struct {
		GLuint id = 0;
		GLint projection, viewProjection, inverseViewProjection, cameraPosition;
	} ssaoProgram_;
	struct {
		GLuint id = 0;
		GLint projection, viewRotation;
	} gtaoProgram_;
	GLuint blurProgram_ = 0;
};
