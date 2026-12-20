#include <world/props.h>

#include <algorithm>
#include <cmath>

static const float pi = 3.14159265f;

// A surface of revolution with a ring of vertices at each height and one at each end, like a globe. point(u, angle)
// gives the surface for u from 0 (the bottom pole) to 1 (the top pole). The triangles go counter-clockwise seen from
// outside, and each vertex's normal is the average of the normals of the triangles around it, weighted by their
// areas, so the surface is lit smoothly. The ray tracer uses the same normals, so both see the same shape.
template <typename Point>
static void AddSolidOfRevolution(ChunkMesh &mesh, int rings, int sides, Material material, Point point) {
	const uint32_t first = (uint32_t)mesh.vertices.size();
	auto add = [&](glm::vec3 p) { mesh.vertices.push_back({ p, glm::vec3(0.0f), glm::vec2(0.0f), (float)material }); };
	add(point(0.0f, 0.0f));
	for (int i = 1; i < rings; ++i) {
		for (int j = 0; j < sides; ++j) add(point((float)i / rings, 2.0f * pi * j / sides));
	}
	add(point(1.0f, 0.0f));
	const uint32_t bottom = first, top = (uint32_t)mesh.vertices.size() - 1;
	auto ring = [&](int i, int j) { return first + 1 + (uint32_t)((i - 1) * sides + (j % sides)); };

	// The angle turns from +z towards +x, which is counter-clockwise seen from above, so going up and round in
	// that order is counter-clockwise seen from outside; the bottom fan, seen from below, goes the other way
	const size_t firstIndex = mesh.indices.size();
	for (int j = 0; j < sides; ++j) {
		mesh.indices.insert(mesh.indices.end(), { bottom, ring(1, j + 1), ring(1, j) });
		for (int i = 1; i < rings - 1; ++i) {
			uint32_t a = ring(i, j), b = ring(i, j + 1), c = ring(i + 1, j + 1), d = ring(i + 1, j);
			mesh.indices.insert(mesh.indices.end(), { a, b, c, a, c, d });
		}
		mesh.indices.insert(mesh.indices.end(), { ring(rings - 1, j), ring(rings - 1, j + 1), top });
	}

	for (size_t k = firstIndex; k < mesh.indices.size(); k += 3) {
		WorldVertex &a = mesh.vertices[mesh.indices[k]], &b = mesh.vertices[mesh.indices[k + 1]], &c = mesh.vertices[mesh.indices[k + 2]];
		glm::vec3 n = glm::cross(b.position - a.position, c.position - a.position);    // its length is twice the area
		a.normal += n;
		b.normal += n;
		c.normal += n;
	}
	for (uint32_t v = first; v < (uint32_t)mesh.vertices.size(); ++v) mesh.vertices[v].normal = glm::normalize(mesh.vertices[v].normal);
}

PropMesh MakeGlassLily() {
	PropMesh lily;

	// The stem: a thin cylinder (as a solid of revolution with straight sides and flat ends), its top inside the bud
	const float stemRadius = 0.012f, stemTop = 0.8f;
	AddSolidOfRevolution(lily.mesh, 3, 8, Stem, [&](float u, float angle) {
		// The rings at u = 1/3 and 2/3 are the edges of the two flat ends
		float y = u < 0.5f ? 0.0f : stemTop;
		float r = (u == 0.0f || u == 1.0f) ? 0.0f : stemRadius;
		return glm::vec3(r * std::sin(angle), y, r * std::cos(angle));
	});
	lily.opaqueIndices = (uint32_t)lily.mesh.indices.size();

	// The bud: round at the bottom, pointed at the top, with five lobes that stand out most halfway up
	const float budBottom = 0.7f, budHeight = 0.3f, budRadius = 0.14f;
	AddSolidOfRevolution(lily.mesh, 24, 40, Glass, [&](float u, float angle) {
		float swell = std::pow(std::max(std::sin(pi * u), 0.0f), 0.8f) * (1.0f - 0.35f * u);    // sin(pi) < 0 in floats
		float lobes = 1.0f + 0.2f * std::cos(5.0f * angle) * std::sin(pi * u);
		float r = budRadius * swell * lobes;
		return glm::vec3(r * std::sin(angle), budBottom + budHeight * u, r * std::cos(angle));
	});
	return lily;
}
