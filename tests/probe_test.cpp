// Tests for the light probes (src/rt/probes.h).
// ctest runs this program: it prints every failed check and exits with 1 if any failed.

#include <rt/job_pool.h>
#include <rt/probes.h>
#include <rt/scene.h>
#include <rt/shade.h>
#include <world/chunk.h>
#include <world/chunk_mesh.h>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <random>
#include <vector>

static int failures = 0;

// Not assert(), because the Release build turns assert() off
#define CHECK(condition) \
	do { \
		if (!(condition)) { \
			std::cerr << __FILE__ << ":" << __LINE__ << ": failed: " #condition << std::endl; \
			++failures; \
		} \
	} while (0)

// A direction folded onto the octahedral map unfolds to itself, and lands inside the square
static void TestOctahedralMap() {
	std::mt19937 random(1);
	std::normal_distribution<float> normal;
	float worst = 0.0f, outside = 0.0f;
	for (int i = 0; i < 100000; ++i) {
		const glm::vec3 d = glm::normalize(glm::vec3(normal(random), normal(random), normal(random)));
		const glm::vec2 e = OctahedralEncode(d);
		outside = std::max(outside, std::max(std::fabs(e.x), std::fabs(e.y)) - 1.0f);
		worst = std::max(worst, glm::length(OctahedralDecode(e) - d));
	}
	const glm::vec3 axes[6] = { glm::vec3(1, 0, 0), glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(0, -1, 0), glm::vec3(0, 0, 1), glm::vec3(0, 0, -1) };
	for (const glm::vec3 &d : axes) worst = std::max(worst, glm::length(OctahedralDecode(OctahedralEncode(d)) - d));
	CHECK(worst < 1e-5f);
	CHECK(outside <= 0.0f);
}

// A chunk of two rooms side by side, 8 by 16 cells each, with a wall between them and walls round them: the panels of
// the west room all shine, and the east room has none
static ChunkLayout TwoRooms() {
	ChunkLayout layout;
	layout.coord = ChunkCoord{ 0, 0 };
	layout.zone = Zone::YellowRooms;
	for (int i = 0; i < chunkCells; ++i) {
		layout.wallX[i][0] = layout.wallX[i][8] = layout.wallX[i][chunkCells] = true;
		layout.wallZ[0][i] = layout.wallZ[chunkCells][i] = true;
	}
	for (int z = 0; z < chunkCells; ++z) {
		for (int x = 0; x < 8; ++x) layout.light[z][x] = Light::On;
	}
	return layout;
}

// A snapshot with `layout` as the chunk at `chunk`, counted from the origin chunk, whose corner is `originCell`;
// the camera stands in the chunk's middle
static void BuildScene(Scene &scene, const ChunkLayout &layout, glm::ivec2 chunk, glm::i64vec2 originCell, const ProbeField &probes) {
	scene.build(chunk * chunkCells + chunkCells / 2 - Scene::size / 2, [&](glm::ivec2 c) -> const ChunkLayout * {
		return c == chunk ? &layout : NULL;
	}, NULL);
	scene.originCell = originCell;
	scene.panelLight = glm::vec3(1.0f, 0.95f, 0.80f) * 9.3f;    // as in render/renderer.cpp
	scene.bounceLight = glm::vec3(0.8f, 0.75f, 0.6f);
	scene.cameraPosition = glm::vec3((chunk.x + 0.5f) * chunkSize, 1.6f, (chunk.y + 0.5f) * chunkSize);
	scene.probes = &probes;
}

// Every material a mid grey that reflects half the light (sRGB 188 is 0.50 in linear light)
static void GreyTextures(MaterialTextures &textures) {
	std::vector<Image> layers(materialCount);
	for (Image &image : layers) {
		image.width = image.height = 4;
		image.pixels.assign(4 * 4 * 4, 188);
	}
	textures.build(layers);
}

// Points just inside an edge of a probe's map, mirrored across the middle of that edge, are almost the same
// direction, as the map folds there; and points just inside the four corners are all almost straight towards -z.
// With the border copied right, bilinear filtering reads almost the same light at each, however the light varies.
static float WorstSeam(const ProbeField &probes, glm::i64vec2 cell, int level) {
	const float in = 1.0f - 1e-4f;
	auto light = [&](glm::vec2 e) { return glm::vec3(probes.sample(cell, level, OctahedralDecode(e))); };
	auto difference = [](glm::vec3 a, glm::vec3 b) { return glm::length(a - b) / std::max(glm::length(a), 1e-3f); };
	float worst = 0.0f;
	for (int k = 1; k < 40; ++k) {
		const float t = -1.0f + k / 20.0f;
		worst = std::max(worst, difference(light(glm::vec2(t, in)), light(glm::vec2(-t, in))));
		worst = std::max(worst, difference(light(glm::vec2(t, -in)), light(glm::vec2(-t, -in))));
		worst = std::max(worst, difference(light(glm::vec2(in, t)), light(glm::vec2(in, -t))));
		worst = std::max(worst, difference(light(glm::vec2(-in, t)), light(glm::vec2(-in, -t))));
	}
	const glm::vec3 corner = light(glm::vec2(in, in));
	worst = std::max(worst, difference(corner, light(glm::vec2(-in, in))));
	worst = std::max(worst, difference(corner, light(glm::vec2(in, -in))));
	worst = std::max(worst, difference(corner, light(glm::vec2(-in, -in))));
	return worst;
}

// The plan's check: a lit room beside a dark one, and no light leaking through the wall between them, neither into
// the dark room's probes nor into its surfaces from the lit room's probes, which are only a cell away. Then the
// probes' maps read smoothly across their edges; moving the floating origin by a chunk leaves the light where it is;
// moving the camera keeps the probes still in the grid; and a new maze forgets them all.
static void TestTwoRooms() {
	JobPool pool(4);
	MaterialTextures textures;
	GreyTextures(textures);
	ProbeField probes(pool, textures);
	const ChunkLayout layout = TwoRooms();
	Scene scene;
	BuildScene(scene, layout, glm::ivec2(0), glm::i64vec2(0), probes);

	// Every probe of the chunk updated 12 times, so that the light has bounced round both rooms many times
	for (int i = 0; i < 12 * ProbeField::count / ProbeField::batchSize; ++i) {
		probes.update(scene, 1);
		probes.wait();
	}
	probes.update(scene, 1);    // takes in the last batch, and starts another
	probes.wait();

	const glm::vec3 directions[6] = { glm::vec3(1, 0, 0), glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0), glm::vec3(0, -1, 0), glm::vec3(0, 0, 1), glm::vec3(0, 0, -1) };
	int untraced = 0, darkLit = 0, brightDark = 0;
	float worstSeam = 0.0f;
	bool finite = true;
	for (int z = 0; z < chunkCells; ++z) {
		for (int x = 0; x < chunkCells; ++x) {
			for (int level = 0; level < ProbeField::levels; ++level) {
				const glm::i64vec2 cell(x, z);
				for (const glm::vec3 &d : directions) {
					const glm::vec4 e = probes.sample(cell, level, d);
					if (e.a != 1.0f) ++untraced;
					if (!std::isfinite(e.r) || !std::isfinite(e.g) || !std::isfinite(e.b)) finite = false;
					if (x >= 8 && glm::vec3(e) != glm::vec3(0.0f)) ++darkLit;
				}
				// A probe in the lit room gets light from below at least: the floor under the panels
				if (x < 8 && glm::vec3(probes.sample(cell, level, glm::vec3(0, -1, 0))).g < 0.1f) ++brightDark;
				if (x < 8) worstSeam = std::max(worstSeam, WorstSeam(probes, cell, level));
			}
		}
	}
	std::cout << "Two rooms: " << untraced << " probe readings untraced, " << darkLit << " lit in the dark room, "
	          << brightDark << " dark in the lit room; worst difference across a map's edge " << worstSeam * 100.0f << "%" << std::endl;
	CHECK(untraced == 0);
	CHECK(finite);
	CHECK(darkLit == 0);
	CHECK(brightDark == 0);
	CHECK(worstSeam < 0.01f);

	// The surfaces either side of the wall between the rooms (its faces are at x = 19.94 and 20.06 m): the wall's
	// face, and the floor and ceiling along it. In the dark room no bounced light at all, although the probes of the
	// lit room are a cell away; in the lit room, some.
	float darkSide = 0.0f, litSide = 1e9f;
	for (float z = 0.3f; z < chunkSize; z += 0.7f) {
		for (float y : { 0.3f, 1.4f, 2.4f }) {
			darkSide = std::max(darkSide, glm::length(BouncedIrradiance(scene, glm::vec3(20.06f, y, z), glm::vec3(1, 0, 0))));
			litSide = std::min(litSide, BouncedIrradiance(scene, glm::vec3(19.94f, y, z), glm::vec3(-1, 0, 0)).g);
		}
		darkSide = std::max(darkSide, glm::length(BouncedIrradiance(scene, glm::vec3(20.1f, 0.0f, z), glm::vec3(0, 1, 0))));
		darkSide = std::max(darkSide, glm::length(BouncedIrradiance(scene, glm::vec3(20.1f, ceilingHeight, z), glm::vec3(0, -1, 0))));
		litSide = std::min(litSide, BouncedIrradiance(scene, glm::vec3(19.9f, 0.0f, z), glm::vec3(0, 1, 0)).g);
		litSide = std::min(litSide, BouncedIrradiance(scene, glm::vec3(19.9f, ceilingHeight, z), glm::vec3(0, -1, 0)).g);
	}
	std::cout << "Beside the wall: bounced light up to " << darkSide << " on the dark side, at least " << litSide << " on the lit side" << std::endl;
	CHECK(darkSide == 0.0f);
	CHECK(litSide > 0.05f);

	// The same chunk with the origin a chunk further west: every point is 40 m further east from the origin, and
	// must get the same light, from the same probes
	Scene moved;
	BuildScene(moved, layout, glm::ivec2(1, 0), glm::i64vec2(-chunkCells, 0), probes);
	float worstShift = 0.0f;
	std::mt19937 random(2);
	std::uniform_real_distribution<float> unit(0.0f, 1.0f);
	for (int i = 0; i < 2000; ++i) {
		const glm::vec3 p(unit(random) * chunkSize, unit(random) * ceilingHeight, unit(random) * chunkSize);
		const glm::vec3 N = directions[i % 6];
		const glm::vec3 here = BouncedIrradiance(scene, p, N), there = BouncedIrradiance(moved, p + glm::vec3(chunkSize, 0.0f, 0.0f), N);
		worstShift = std::max(worstShift, glm::length(here - there) / std::max(glm::length(here), 1e-3f));
	}
	std::cout << "Origin moved by a chunk: the light differs by at most " << worstShift * 100.0f << "%" << std::endl;
	CHECK(worstShift < 1e-4f);

	// The camera moves 3 cells east: the chunk's probes all stay in the grid, still traced
	Scene walked = scene;
	walked.cameraPosition.x += 3.0f * cellSize;
	probes.update(walked, 1);
	probes.wait();
	int lost = 0;
	for (int z = 0; z < chunkCells; ++z) {
		for (int x = 0; x < chunkCells; ++x) {
			if (!probes.inGrid(glm::i64vec2(x, z)) || probes.sample(glm::i64vec2(x, z), 0, glm::vec3(0, 1, 0)).a != 1.0f) ++lost;
		}
	}
	CHECK(lost == 0);
	CHECK(probes.corner() == glm::i64vec2(8 + 3 - ProbeField::size / 2, 8 - ProbeField::size / 2));

	// A new maze: no probe is traced any more until its batch comes round
	probes.update(walked, 2);
	int kept = 0;
	for (int z = 0; z < chunkCells; ++z) {
		for (int x = 0; x < chunkCells; ++x) {
			if (probes.sample(glm::i64vec2(x, z), 1, glm::vec3(0, 1, 0)).a != 0.0f) ++kept;
		}
	}
	CHECK(kept == 0);
	probes.wait();
}

int main() {
	TestOctahedralMap();
	TestTwoRooms();
	if (failures == 0) std::cout << "All light probe tests passed" << std::endl;
	return failures == 0 ? 0 : 1;
}
