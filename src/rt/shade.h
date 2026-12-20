#pragma once

#include <render/texture.h>
#include <rt/scene.h>
#include <rt/trace.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// Shading on the CPU: the light that a surface a ray has met sends back along the ray, worked out exactly as
// shaders/lighting.frag works it out for a pixel, so that what is seen in a mirror matches what is seen directly.

// The CPU's copy of the materials' textures, the same images as the GPU's texture array (render/renderer.cpp makes
// them), each with its mip levels, kept as sRGB bytes as on the GPU and read with trilinear filtering
class MaterialTextures {
public:
	// The layers in the order of the Material list (world/chunk_mesh.h), all square and a power of two across
	void build(const std::vector<Image> &layers);

	// The colour (linear) of a material at uv, where a pixel, or a ray's cone, covers `footprint` metres of it
	glm::vec3 sample(int material, glm::vec2 uv, float footprint) const;

private:
	struct Level {
		int size;
		std::vector<uint32_t> texels;    // RGBA, red in the lowest byte, sRGB
	};
	glm::vec3 bilinear(const Level &level, glm::vec2 uv) const;

	std::vector<std::vector<Level>> layers_;    // a layer of one colour is kept as a single texel
	float linear_[256];                         // sRGB byte to linear colour
};

// The light the surface at `hit` sends back along the ray that met it (which went along `direction`): from the
// panels near it that nothing hides, the flashlight, the bounced light, and the light it gives off. Without the haze,
// and without ambient occlusion. `footprint` is how many metres of the surface the ray's cone covers, for the texture.
glm::vec3 Shade(const Scene &scene, const MaterialTextures &textures, const Hit &hit, glm::vec3 direction, float footprint);

// The light the surface at `hit` sends back along the ray, as the light probes see it (rt/probes.h): diffuse only,
// from the panels near it that nothing hides and the bounced light; and without the light a panel gives off itself,
// as the lighting pass adds that straight from the panel, so a probe that kept it would count it twice
glm::vec3 ShadeDiffuse(const Scene &scene, const MaterialTextures &textures, const Hit &hit, glm::vec3 direction, float footprint);

// The irradiance of the bounced light at a point of a surface facing N: from the scene's light probes, read as
// shaders/lighting.frag reads them; or, where there are none or none near has been traced, the light grid's stand-in
glm::vec3 BouncedIrradiance(const Scene &scene, glm::vec3 position, glm::vec3 N);

// The colour of the distance, as shaders/lighting.frag has it
extern const glm::vec3 hazeColour;

// What a colour seen `length` metres away looks like through the haze, as in shaders/lighting.frag
glm::vec3 Hazed(glm::vec3 colour, float length);
