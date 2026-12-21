#include <world/props.h>

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>

static const float pi = 3.14159265f;

// A surface of revolution with a ring of vertices at each height and one at each end, like a globe. point(u, angle)
// gives the surface for u from 0 (the bottom pole) to 1 (the top pole). The triangles go counter-clockwise seen from
// outside, and each vertex's normal is the average of the normals of the triangles around it, weighted by their
// areas, so the surface is lit smoothly. The ray tracer uses the same normals, so both see the same shape.
// Every vertex gets the texture coordinates `uv`.
template <typename Point>
static void AddSolidOfRevolution(ChunkMesh &mesh, int rings, int sides, Material material, Point point, glm::vec2 uv = glm::vec2(0.0f)) {
	const uint32_t first = (uint32_t)mesh.vertices.size();
	auto add = [&](glm::vec3 p) { mesh.vertices.push_back({ p, glm::vec3(0.0f), uv, (float)material }); };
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

glm::vec3 PaintColour(Paint paint) {
	static const glm::vec3 colours[paintCount] = {
		glm::vec3(0.86f, 0.84f, 0.79f),    // off-white
		glm::vec3(0.47f, 0.48f, 0.50f),    // office grey
		glm::vec3(0.13f, 0.13f, 0.14f),    // charcoal
		glm::vec3(0.76f, 0.69f, 0.55f),    // beige
		glm::vec3(0.62f, 0.46f, 0.29f),    // cardboard
		glm::vec3(0.45f, 0.30f, 0.18f),    // wood
		glm::vec3(0.95f, 0.78f, 0.12f),    // safety yellow
		glm::vec3(0.97f, 0.42f, 0.08f),    // traffic orange
		glm::vec3(0.72f, 0.11f, 0.09f),    // signal red
		glm::vec3(0.36f, 0.60f, 0.86f),    // water blue
		glm::vec3(0.12f, 0.27f, 0.62f),    // bucket blue
		glm::vec3(0.55f, 0.70f, 0.95f),    // screen blue (it glows)
		glm::vec3(0.66f, 0.67f, 0.69f),    // steel
		glm::vec3(0.06f, 0.06f, 0.06f),    // black plastic
		glm::vec3(0.45f, 0.95f, 0.85f),    // glowing cyan
		glm::vec3(1.00f, 0.86f, 0.62f),    // glowing warm white
		glm::vec3(0.20f, 0.42f, 0.14f),    // leaf green
		glm::vec3(0.46f, 0.20f, 0.58f),    // petal violet
	};
	return colours[paint];
}

glm::vec2 PaintUV(Paint paint) {
	return (glm::vec2((float)(paint % paletteColumns), (float)(paint / paletteColumns)) + 0.5f) / glm::vec2(paletteColumns, paletteRows);
}

namespace {

// Add the box [lo, hi], turned and moved by `transform` (turns and moves only): six flat faces, their corners going
// counter-clockwise seen from outside, in one colour of the palette. A part fixed to another goes a few millimetres
// into it, so that no two faces lie in one plane, where it could not be told which is in front.
void AddBox(ChunkMesh &mesh, const glm::mat4 &transform, glm::vec3 lo, glm::vec3 hi, Material material, Paint paint) {
	const glm::vec2 uv = PaintUV(paint);
	for (int axis = 0; axis < 3; ++axis) {
		// The face's corners, in the plane of its two other axes a and b, taken so that a x b is the axis: going
		// (lo, lo), (hi, lo), (hi, hi), (lo, hi) in a and b is counter-clockwise seen from the +axis side
		const int a = (axis + 1) % 3, b = (axis + 2) % 3;
		for (int side = 0; side < 2; ++side) {
			glm::vec3 c[4];
			for (int k = 0; k < 4; ++k) {
				c[k][axis] = side == 0 ? lo[axis] : hi[axis];
				c[k][a] = (k == 1 || k == 2) ? hi[a] : lo[a];
				c[k][b] = (k == 2 || k == 3) ? hi[b] : lo[b];
			}
			if (side == 0) std::swap(c[1], c[3]);    // seen from the -axis side, the other way round
			glm::vec3 normal(0.0f);
			normal[axis] = side == 0 ? -1.0f : 1.0f;
			normal = glm::normalize(glm::mat3(transform) * normal);
			const uint32_t first = (uint32_t)mesh.vertices.size();
			for (int k = 0; k < 4; ++k) mesh.vertices.push_back({ glm::vec3(transform * glm::vec4(c[k], 1.0f)), normal, uv, (float)material });
			mesh.indices.insert(mesh.indices.end(), { first, first + 1, first + 2, first, first + 2, first + 3 });
		}
	}
}

// A round part, standing upright at (x, z): `profile` gives its radius at each of its heights, bottom to top, and it is
// closed by flat discs at both ends
void AddRound(ChunkMesh &mesh, glm::vec2 at, const std::vector<glm::vec2> &profile, int sides, Material material, Paint paint) {
	const int rings = (int)profile.size() + 1;    // the profile's rings, between the two poles
	AddSolidOfRevolution(mesh, rings, sides, material, [&](float u, float angle) {
		const int i = (int)std::lround(u * rings);
		const glm::vec2 p = i == 0 ? glm::vec2(0.0f, profile.front().y) : i == rings ? glm::vec2(0.0f, profile.back().y) : profile[i - 1];
		return glm::vec3(at.x + p.x * std::sin(angle), p.y, at.y + p.x * std::cos(angle));
	}, PaintUV(paint));
}

glm::mat4 Moved(glm::vec3 to) {
	return glm::translate(glm::mat4(1.0f), to);
}

glm::mat4 Turned(glm::vec3 to, float degrees, glm::vec3 axis) {
	return glm::rotate(glm::translate(glm::mat4(1.0f), to), glm::radians(degrees), axis);
}

const glm::mat4 still(1.0f);
const glm::vec3 xAxis(1.0f, 0.0f, 0.0f), yAxis(0.0f, 1.0f, 0.0f), zAxis(0.0f, 0.0f, 1.0f);

// An office chair on a five-legged base, as a cross of two bars on castors, turned a little on its pole
void MakeOfficeChair(ChunkMesh &m) {
	AddBox(m, still, glm::vec3(-0.30f, 0.03f, -0.025f), glm::vec3(0.30f, 0.06f, 0.025f), Glossy, BlackPlastic);
	AddBox(m, still, glm::vec3(-0.024f, 0.032f, -0.30f), glm::vec3(0.024f, 0.058f, 0.30f), Glossy, BlackPlastic);
	for (const glm::vec3 &c : { glm::vec3(0.27f, 0, 0), glm::vec3(-0.27f, 0, 0), glm::vec3(0, 0, 0.27f), glm::vec3(0, 0, -0.27f) }) {
		AddBox(m, Moved(c), glm::vec3(-0.02f, 0.0f, -0.02f), glm::vec3(0.02f, 0.035f, 0.02f), Glossy, BlackPlastic);
	}
	AddRound(m, glm::vec2(0.0f), { glm::vec2(0.025f, 0.045f), glm::vec2(0.025f, 0.45f) }, 10, Glossy, Steel);
	AddBox(m, still, glm::vec3(-0.24f, 0.43f, -0.22f), glm::vec3(0.24f, 0.51f, 0.24f), Painted, Charcoal);
	AddBox(m, still, glm::vec3(-0.03f, 0.44f, -0.27f), glm::vec3(0.03f, 0.62f, -0.205f), Glossy, Steel);
	AddBox(m, Turned(glm::vec3(0.0f, 0.56f, -0.25f), -8.0f, xAxis), glm::vec3(-0.22f, 0.0f, -0.03f), glm::vec3(0.22f, 0.5f, 0.03f), Painted, Charcoal);
}

// A desk against the wall, with a set of drawers under its right side and a sheet of paper left on it
void MakeDesk(ChunkMesh &m) {
	AddBox(m, still, glm::vec3(-0.6f, 0.71f, -0.3f), glm::vec3(0.6f, 0.75f, 0.3f), Painted, Wood);
	for (float x : { -0.55f, 0.55f }) {
		for (float z : { -0.25f, 0.25f }) AddBox(m, Moved(glm::vec3(x, 0, z)), glm::vec3(-0.02f, 0.0f, -0.02f), glm::vec3(0.02f, 0.72f, 0.02f), Glossy, Steel);
	}
	AddBox(m, still, glm::vec3(0.1f, 0.06f, -0.27f), glm::vec3(0.52f, 0.72f, 0.26f), Painted, OfficeGrey);
	for (float y : { 0.2f, 0.4f, 0.6f }) AddBox(m, still, glm::vec3(0.25f, y, 0.255f), glm::vec3(0.37f, y + 0.02f, 0.285f), Glossy, Steel);
	AddBox(m, Turned(glm::vec3(-0.25f, 0.749f, 0.02f), 12.0f, yAxis), glm::vec3(-0.105f, 0.0f, -0.15f), glm::vec3(0.105f, 0.004f, 0.15f), Painted, OffWhite);
}

// A filing cabinet of four drawers, the second pulled out a little
void MakeFilingCabinet(ChunkMesh &m) {
	AddBox(m, still, glm::vec3(-0.23f, 0.0f, -0.3f), glm::vec3(0.23f, 1.32f, 0.27f), Glossy, OfficeGrey);
	for (int i = 0; i < 4; ++i) {
		const float y = 0.03f + 0.32f * i, out = i == 2 ? 0.12f : 0.0f;
		if (out > 0.0f) AddBox(m, still, glm::vec3(-0.2f, y + 0.02f, 0.265f), glm::vec3(0.2f, y + 0.27f, 0.275f + out), Glossy, OfficeGrey);
		AddBox(m, still, glm::vec3(-0.21f, y, 0.265f + out), glm::vec3(0.21f, y + 0.29f, 0.29f + out), Glossy, OfficeGrey);
		AddBox(m, still, glm::vec3(-0.07f, y + 0.19f, 0.285f + out), glm::vec3(0.07f, y + 0.21f, 0.31f + out), Glossy, Steel);
	}
}

// A yellow wet floor sign: two boards leaning together at the top
void MakeWetFloorSign(ChunkMesh &m) {
	const float lean = glm::degrees(std::atan2(0.13f, 0.62f));
	AddBox(m, Turned(glm::vec3(0.0f, 0.0f, 0.13f), -lean, xAxis), glm::vec3(-0.15f, 0.0f, -0.008f), glm::vec3(0.15f, 0.63f, 0.008f), Glossy, SafetyYellow);
	AddBox(m, Turned(glm::vec3(0.0f, 0.0f, -0.13f), lean, xAxis), glm::vec3(-0.15f, 0.0f, -0.008f), glm::vec3(0.15f, 0.63f, 0.008f), Glossy, SafetyYellow);
	AddBox(m, Turned(glm::vec3(0.0f, 0.0f, 0.13f), -lean, xAxis), glm::vec3(-0.04f, 0.28f, 0.005f), glm::vec3(0.04f, 0.4f, 0.011f), Painted, BlackPlastic);
}

// A traffic cone on a square base, with a white band
void MakeTrafficCone(ChunkMesh &m) {
	AddBox(m, still, glm::vec3(-0.18f, 0.0f, -0.18f), glm::vec3(0.18f, 0.03f, 0.18f), Painted, BlackPlastic);
	AddRound(m, glm::vec2(0.0f), { glm::vec2(0.13f, 0.025f), glm::vec2(0.022f, 0.7f) }, 16, Glossy, TrafficOrange);
	auto radius = [](float y) { return 0.13f + (0.022f - 0.13f) * (y - 0.025f) / 0.675f + 0.004f; };
	AddRound(m, glm::vec2(0.0f), { glm::vec2(radius(0.38f), 0.38f), glm::vec2(radius(0.5f), 0.5f) }, 16, Painted, OffWhite);
}

// A mop bucket with the mop standing in it, and a wringer on its side
void MakeMopBucket(ChunkMesh &m) {
	AddRound(m, glm::vec2(0.0f), { glm::vec2(0.15f, 0.0f), glm::vec2(0.19f, 0.3f) }, 18, Glossy, SafetyYellow);
	AddBox(m, still, glm::vec3(0.1f, 0.22f, -0.08f), glm::vec3(0.21f, 0.42f, 0.08f), Glossy, Steel);
	AddBox(m, Turned(glm::vec3(-0.03f, 0.25f, 0.0f), 14.0f, zAxis), glm::vec3(-0.012f, 0.0f, -0.012f), glm::vec3(0.012f, 1.05f, 0.012f), Painted, Wood);
}

// A few cardboard boxes, stacked roughly
void MakeCardboardBoxes(ChunkMesh &m) {
	AddBox(m, Turned(glm::vec3(0.0f), 5.0f, yAxis), glm::vec3(-0.25f, 0.0f, -0.2f), glm::vec3(0.25f, 0.4f, 0.2f), Painted, Cardboard);
	AddBox(m, Turned(glm::vec3(0.02f, 0.395f, 0.0f), 22.0f, yAxis), glm::vec3(-0.18f, 0.0f, -0.15f), glm::vec3(0.18f, 0.28f, 0.15f), Painted, Cardboard);
	AddBox(m, Turned(glm::vec3(-0.02f, 0.67f, 0.01f), 47.0f, yAxis), glm::vec3(-0.1f, 0.0f, -0.09f), glm::vec3(0.1f, 0.14f, 0.09f), Painted, Cardboard);
}

// A water cooler: a cabinet with two taps, and the bottle upside down on top
void MakeWaterCooler(ChunkMesh &m) {
	AddBox(m, still, glm::vec3(-0.16f, 0.0f, -0.16f), glm::vec3(0.16f, 0.95f, 0.16f), Painted, OffWhite);
	AddBox(m, still, glm::vec3(-0.07f, 0.76f, 0.155f), glm::vec3(-0.03f, 0.8f, 0.2f), Glossy, SignalRed);
	AddBox(m, still, glm::vec3(0.03f, 0.76f, 0.155f), glm::vec3(0.07f, 0.8f, 0.2f), Glossy, WaterBlue);
	AddBox(m, still, glm::vec3(-0.1f, 0.6f, 0.155f), glm::vec3(0.1f, 0.62f, 0.21f), Painted, Charcoal);
	AddRound(m, glm::vec2(0.0f), { glm::vec2(0.03f, 0.93f), glm::vec2(0.03f, 0.99f), glm::vec2(0.13f, 1.06f), glm::vec2(0.13f, 1.38f), glm::vec2(0.1f, 1.42f) },
		18, Glossy, WaterBlue);
}

// A vending machine with a lit window, the only light in a dark room
void MakeVendingMachine(ChunkMesh &m) {
	AddBox(m, still, glm::vec3(-0.42f, 0.0f, -0.3f), glm::vec3(0.42f, 1.85f, 0.27f), Glossy, SignalRed);
	AddBox(m, still, glm::vec3(-0.36f, 0.55f, 0.265f), glm::vec3(0.1f, 1.7f, 0.28f), Glowing, GlowWarm);
	AddBox(m, still, glm::vec3(0.16f, 0.9f, 0.265f), glm::vec3(0.36f, 1.6f, 0.285f), Painted, Charcoal);
	for (int i = 0; i < 4; ++i) AddBox(m, still, glm::vec3(0.21f, 1.35f - 0.1f * i, 0.28f), glm::vec3(0.31f, 1.4f - 0.1f * i, 0.29f), Glowing, GlowCyan);
	AddBox(m, still, glm::vec3(-0.3f, 0.12f, 0.265f), glm::vec3(0.2f, 0.35f, 0.28f), Painted, BlackPlastic);
}

// An old television on the floor, its screen glowing with nothing on
void MakeCrtTelevision(ChunkMesh &m) {
	AddBox(m, still, glm::vec3(-0.25f, 0.0f, -0.14f), glm::vec3(0.25f, 0.42f, 0.3f), Painted, Beige);
	AddBox(m, still, glm::vec3(-0.17f, 0.05f, -0.32f), glm::vec3(0.17f, 0.36f, -0.135f), Painted, Beige);
	AddBox(m, still, glm::vec3(-0.2f, 0.07f, 0.295f), glm::vec3(0.14f, 0.36f, 0.31f), Glowing, ScreenBlue);
	AddBox(m, still, glm::vec3(0.16f, 0.27f, 0.295f), glm::vec3(0.21f, 0.31f, 0.33f), Painted, Charcoal);
	AddBox(m, still, glm::vec3(0.16f, 0.17f, 0.295f), glm::vec3(0.21f, 0.21f, 0.33f), Painted, Charcoal);
}

// Glowcaps: a cluster of pale mushrooms whose caps glow
void MakeGlowcaps(ChunkMesh &m) {
	struct Cap {
		glm::vec2 at;
		float height, radius;
	};
	const Cap caps[] = { { glm::vec2(0.0f), 0.22f, 0.09f }, { glm::vec2(0.09f, 0.05f), 0.14f, 0.06f }, { glm::vec2(-0.08f, 0.06f), 0.1f, 0.05f },
		{ glm::vec2(0.04f, -0.09f), 0.17f, 0.07f }, { glm::vec2(-0.07f, -0.06f), 0.07f, 0.04f } };
	for (const Cap &c : caps) {
		AddRound(m, c.at, { glm::vec2(0.18f * c.radius + 0.004f, 0.0f), glm::vec2(0.14f * c.radius + 0.003f, c.height + 0.01f) }, 8, Painted, OffWhite);
		const float h = c.height, r = c.radius;
		AddRound(m, c.at, { glm::vec2(r, h), glm::vec2(0.92f * r, h + 0.3f * r), glm::vec2(0.6f * r, h + 0.62f * r), glm::vec2(0.25f * r, h + 0.78f * r) },
			14, Glowing, GlowCyan);
	}
}

}

const PropMesh &PropMeshOf(PropKind kind) {
	// Made the first time they are asked for (C++11 makes that safe across threads), and kept
	static const std::vector<PropMesh> meshes = [] {
		std::vector<PropMesh> all(propKindCount);
		for (int k = 0; k < propKindCount; ++k) {
			PropMesh &p = all[k];
			switch ((PropKind)k) {
			case PropKind::GlassLily: p = MakeGlassLily(); continue;
			case PropKind::OfficeChair: MakeOfficeChair(p.mesh); break;
			case PropKind::Desk: MakeDesk(p.mesh); break;
			case PropKind::FilingCabinet: MakeFilingCabinet(p.mesh); break;
			case PropKind::WetFloorSign: MakeWetFloorSign(p.mesh); break;
			case PropKind::TrafficCone: MakeTrafficCone(p.mesh); break;
			case PropKind::MopBucket: MakeMopBucket(p.mesh); break;
			case PropKind::CardboardBoxes: MakeCardboardBoxes(p.mesh); break;
			case PropKind::WaterCooler: MakeWaterCooler(p.mesh); break;
			case PropKind::VendingMachine: MakeVendingMachine(p.mesh); break;
			case PropKind::CrtTelevision: MakeCrtTelevision(p.mesh); break;
			case PropKind::Glowcaps: MakeGlowcaps(p.mesh); break;
			case PropKind::Tendril: case PropKind::WatcherBloom: break;    // living: src/creatures/plants.h
			}
			// 1 mm off the floor, so that no face lies in the floor's plane, where neither the GPU nor the ray tracer
			// could tell which of the two is in front
			for (WorldVertex &v : p.mesh.vertices) v.position.y += 0.001f;
			p.opaqueIndices = (uint32_t)p.mesh.indices.size();
		}
		return all;
	}();
	return meshes[(int)kind];
}

Rect PropFootprint(PropKind kind) {
	auto rect = [](float x0, float z0, float x1, float z1) { return Rect{ glm::vec2(x0, z0), glm::vec2(x1, z1) }; };
	switch (kind) {
	case PropKind::GlassLily: return rect(-glassLilyRadius, -glassLilyRadius, glassLilyRadius, glassLilyRadius);
	case PropKind::OfficeChair: return rect(-0.3f, -0.36f, 0.3f, 0.3f);
	case PropKind::Desk: return rect(-0.6f, -0.3f, 0.6f, 0.3f);
	case PropKind::FilingCabinet: return rect(-0.23f, -0.3f, 0.23f, 0.43f);
	case PropKind::WetFloorSign: return rect(-0.16f, -0.16f, 0.16f, 0.16f);
	case PropKind::TrafficCone: return rect(-0.18f, -0.18f, 0.18f, 0.18f);
	case PropKind::MopBucket: return rect(-0.29f, -0.19f, 0.21f, 0.19f);
	case PropKind::CardboardBoxes: return rect(-0.28f, -0.28f, 0.28f, 0.28f);
	case PropKind::WaterCooler: return rect(-0.16f, -0.16f, 0.16f, 0.21f);
	case PropKind::VendingMachine: return rect(-0.42f, -0.3f, 0.42f, 0.29f);
	case PropKind::CrtTelevision: return rect(-0.25f, -0.32f, 0.25f, 0.33f);
	case PropKind::Glowcaps: return rect(-0.18f, -0.18f, 0.18f, 0.18f);
	case PropKind::Tendril: return rect(-0.12f, -0.12f, 0.12f, 0.12f);    // under it: nobody walks through it
	case PropKind::WatcherBloom: return rect(-0.15f, -0.15f, 0.15f, 0.15f);
	}
	return rect(0.0f, 0.0f, 0.0f, 0.0f);
}

Rect PropBounds(const Prop &prop) {
	// The footprint's corners turned by the prop's yaw, as the mesh is: local +z goes to (sin yaw, cos yaw)
	const Rect f = PropFootprint(prop.kind);
	const float c = std::cos(prop.yaw), s = std::sin(prop.yaw);
	Rect bounds{ glm::vec2(1e9f), glm::vec2(-1e9f) };
	for (const glm::vec2 &p : { f.min, f.max, glm::vec2(f.min.x, f.max.y), glm::vec2(f.max.x, f.min.y) }) {
		const glm::vec2 turned(c * p.x + s * p.y, -s * p.x + c * p.y);
		bounds.min = glm::min(bounds.min, prop.position + turned);
		bounds.max = glm::max(bounds.max, prop.position + turned);
	}
	return bounds;
}

bool StandsAgainstWall(PropKind kind) {
	return kind == PropKind::Desk || kind == PropKind::FilingCabinet || kind == PropKind::WaterCooler || kind == PropKind::VendingMachine;
}
