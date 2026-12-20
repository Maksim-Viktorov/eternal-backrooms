#include <rt/specular.h>

#include <world/props.h>

#include <algorithm>
#include <cmath>
#include <memory>

Specular::Specular() : pool_(JobPool::DefaultThreads()) {
	scene_.lily = std::make_shared<const TracedMesh>(MakeGlassLily());
}

void Specular::loadMaterials(const std::vector<Image> &layers) {
	textures_.build(layers);
}

void Specular::renderDirect(int width, int height, std::vector<glm::vec3> &pixels) {
	pixels.assign((size_t)width * height, glm::vec3(0.0f));
	// The ray through the middle of pixel (x, y), from the camera through the point it shows on the far plane
	auto direction = [&](float x, float y) {
		glm::vec4 p = scene_.inverseViewProjection * glm::vec4(x / width * 2.0f - 1.0f, y / height * 2.0f - 1.0f, 1.0f, 1.0f);
		return glm::normalize(glm::vec3(p) / p.w - scene_.cameraPosition);
	};
	// How wide a pixel looks from the camera, in radians: a ray's cone widens by this much per metre
	const float pixelAngle = std::acos(std::min(1.0f, glm::dot(direction(width * 0.5f, height * 0.5f), direction(width * 0.5f, height * 0.5f + 1.0f))));

	JobPool::Batch batch;
	const int rowsPerJob = 8;
	for (int first = 0; first < height; first += rowsPerJob) {
		pool_.submit(JobPool::Frame, batch, [&, first] {
			for (int y = first; y < std::min(first + rowsPerJob, height); ++y) {
				for (int x = 0; x < width; ++x) {
					const Ray ray = MakeRay(scene_.cameraPosition, direction(x + 0.5f, y + 0.5f));
					Hit hit;
					glm::vec3 colour = hazeColour;    // what a ray that meets nothing sees, as the GPU's empty pixels
					if (Trace(scene_, ray, 0.0f, 200.0f, hit)) {
						// The pixel's footprint on the surface: the cone's width there, stretched by the slant, which a
						// square root shares between the two directions (the GPU filters textures anisotropically)
						float slant = std::max(std::fabs(glm::dot(hit.normal, ray.direction)), 0.01f);
						colour = Hazed(Shade(scene_, textures_, hit, ray.direction, pixelAngle * hit.t / std::sqrt(slant)), hit.t);
					}
					pixels[(size_t)y * width + x] = colour;
				}
			}
		});
	}
	pool_.wait(batch);
}
