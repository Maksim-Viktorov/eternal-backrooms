#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

#include <render/overlay.h>
#include <render/renderer.h>
#include <anim/model.h>
#include <app/camera.h>
#include <app/camera_path.h>
#include <app/flythrough.h>
#include <audio/audio.h>
#include <audio/soundscape.h>
#include <app/player.h>
#include <creatures/director.h>
#include <creatures/monster.h>
#include <creatures/moths.h>
#include <creatures/plants.h>
#include <world/hash.h>
#include <world/showcase.h>
#include <world/world.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>

#ifdef __linux__
#include <unistd.h>    // sysconf, for the soak test's memory
#endif

// Eternal Backrooms
//
// An endless maze, built around you as you walk (src/world/). For now it is lit by a soft placeholder light;
// the real lighting comes next.
//
// Controls
//   W / S or Up / Down  walk forwards / backwards
//   Left / Right        turn left / right
//   A / D               step sideways
//   Mouse               look around (Tab releases the mouse, or captures it again)
//   Shift               run
//   1                   ambient occlusion: off, SSAO, GTAO
//   2                   bloom on / off
//   3                   light probes on / off: the light that bounces around, ray traced (else a stand-in)
//   4                   ray tracing on / off: what mirrors, glass, water and wet floors show (the specular layer)
//   5                   shadow maps on / off: without them, only walls block the panels' light
//   F                   flashlight on / off
//   N                   noclip: fly through walls, floors and ceilings
//   T                   teleport 1,000,000 m east
//   G                   a new maze (a new seed)
//   H                   send the Hollow now (after its omen)
//   C                   the camera path: glide along the maze to a far cell, or stop
//   P                   pause time: the Hollow, the plants, the moths and the panels stand still
//   M                   sound off / on
//   6                   the next debug view: albedo, normals, roughness, emission, depth, ambient occlusion, bloom,
//                       the shadow maps, the specular layer, the bounced light alone, the light probes as balls,
//                       the map (the maze from above, chunks coloured by zone), the creatures' skeletons over the
//                       final picture, and back to the final picture
//   9                   the creatures' skeletons over the picture, or not
//   0                   the stats: frame rate, GPU time per pass, the ray tracer, where you are, the Hollow
//   F1                  help: every key
//   F12                 save a screenshot in the folder the program runs from
//   Esc                 quit
//
// Developer options
//   --seed n                             build the maze from seed n (1 if not given)
//   --pose name                          start from a named viewpoint (see poses[] below)
//   --view name                          start in a debug view (see ViewName in src/render/renderer.cpp)
//   --flashlight                         start with the flashlight on
//   --ao name                            start with this ambient occlusion (see OcclusionName in
//                                        src/render/ambient_occlusion.cpp)
//   --bloom on|off                       start with bloom on (the default) or off
//   --gi on|off                          start with the light probes on (the default) or off
//   --rt on|off                          start with ray tracing on (the default) or off
//   --screenshot file.png [--frames n]   draw n frames (1 if not given) in a hidden window,
//                                        save the last one as a PNG file, and quit
//   --rt-compare file.png [--frames n]   as --screenshot, but without ambient occlusion and the specular layer,
//                                        which the CPU's picture does not have; then trace and shade the same picture
//                                        on the CPU, print how far it is from the lighting pass's, and save the two
//                                        side by side with their difference
//   --flight-test                        fly east through walls for 2 minutes, teleport, fly 5 s, make a new maze,
//                                        fly 5 s more, in a hidden window and 1/60 s steps; print the slowest frame, quit
//   --benchmark file.csv                 walk the camera path from the start through the corridor and the props
//                                        viewpoints and back, in a hidden window and 1/60 s steps; save every frame's
//                                        time and the GPU's passes as a CSV file; print the averages, quit
//   --soak minutes                       glide from far cell to far cell along camera paths for this many minutes of
//                                        game time, teleporting every 2 minutes and making a new maze every 5, in a
//                                        hidden window; print the memory used and the chunks loaded every 30 s, quit
//   --resize-test                        draw 20 frames at each of 9 sizes in turn, from 1 x 1 to 2560 x 1440 and back
//                                        to 1280 x 720, in a hidden window; print the OpenGL errors, quit (with
//                                        --screenshot file.png --frames 180, save the last frame)
//   --stats                              start with the stats shown
//   --mute                               start with the sound off
//   --sound-file file.wav                with --screenshot or --flight-test: mix the sound of the frames drawn, in step
//                                        with them, and save it as a WAV file
//   --demo                               the flythrough: the camera flies through the showcase level on its own, as
//                                        assets/demo/flythrough.txt says, changing the settings and captioning them
//                                        (src/app/flythrough.h), and the program closes at its end
//   --demo-shots folder                  the flythrough in a hidden window and 1/60 s steps, a picture of every second
//                                        saved in the folder (000.png, 001.png and so on), text and all, and where the
//                                        Hollow is printed every second

static GLFWwindow *window;
static int windowWidth = 1280;
static int windowHeight = 720;

static void key_callback(GLFWwindow *window, int key, int scancode, int action, int mode);
static void SetMouseCaptured(bool captured);

// Camera: first person. The mouse turns it while the window has captured the mouse.
static Camera camera;
static const float turnSpeed = 2.0f;              // Left / Right keys, in radians per second
static const float mouseSensitivity = 0.0025f;    // radians per pixel of mouse movement
static bool mouseCaptured = false;
static double lastCursorX = 0.0, lastCursorY = 0.0;

// The player walks the camera around
static Player player;

static bool KeyDown(int key) {
	return glfwGetKey(window, key) == GLFW_PRESS;
}

// Keys that change the world wait for the main loop, which owns it
static bool teleportPressed = false;
static bool newSeedPressed = false;

// The sound is off (key M)
static bool muted = false;

// What is written over the picture (src/render/overlay.h): the help (F1), the stats (0), and a caption for two seconds
// after a key changes something, so that a video explains itself
static bool showHelp = false, showStats = false;
static std::string caption;
static double captionAt = -100.0;    // when it was set, in real seconds
static void Caption(const std::string &text)
{
	caption = text;
	captionAt = glfwGetTime();
	std::cout << text << std::endl;
}
static const char *helpText =
	"W, S or Up, Down: walk forwards, backwards\n"
	"A, D: step sideways\n"
	"Left, Right or the mouse: look around\n"
	"Shift: run\n"
	"F: flashlight\n"
	"N: noclip (fly through walls)\n"
	"T: teleport 1,000,000 m east\n"
	"G: a new maze\n"
	"H: send the Hollow now\n"
	"C: camera path\n"
	"P: pause time\n"
	"M: sound off, on\n"
	"1: ambient occlusion: off, SSAO, GTAO\n"
	"2: bloom\n"
	"3: light probes (bounced light)\n"
	"4: ray tracing (mirrors, glass, water)\n"
	"5: shadow maps\n"
	"6: next debug view\n"
	"9: skeletons\n"
	"0: stats\n"
	"F1: this help\n"
	"F12: screenshot\n"
	"Tab: release the mouse\n"
	"Esc: quit";

// Time stands still (key P): the Hollow, the plants, the moths and the panels stop, while the player can still move
static bool paused = false;
// More keys for the main loop: send the Hollow (H), start or stop the camera path (C), save a screenshot (F12)
static bool callHollowPressed = false, cameraPathPressed = false, screenshotPressed = false;

// What the renderer draws besides the maze: the flashlight (key F), ambient occlusion (key 1), bloom (key 2), and
// which debug view (key 6)
static RenderSettings renderSettings;

// One teleport goes 25,000 chunks east: 1,000,000 m
static const int64_t teleportChunks = 25000;

// The flight test (--flight-test): what it measures, and when it teleports, makes a new maze and stops,
// in seconds of game time
struct FlightTest {
	bool on = false;
	const float teleportAt = 120.0f, newMazeAt = 125.0f, stopAt = 130.0f;
	bool teleported = false, newMaze = false;
	int frames = 0, slowFrames = 0, slowestFrame = 0, bordersCrossed = 0;
	double firstFrame = 0.0, slowest = 0.0;    // seconds
	int tracedFrames = 0;                      // frames with a specular layer, and its time on the CPU in them
	double tracedMs = 0.0, slowestTracedMs = 0.0, rays = 0.0;
	int framesAtScale[5] = {};                 // of those frames, how many at each of the layer's scales (2 to 4)
	double probesFrom = 0.0;                   // when the first frame ended, in real seconds, and the light probes'
	uint64_t probeUpdatesFrom = 0, probeRaysFrom = 0;    // updates and rays by then
};
static FlightTest flight;

// The benchmark (--benchmark): a walk along the camera path, every frame timed
struct Benchmark {
	const char *file = NULL;
	std::ofstream csv;
	std::vector<double> frameMs;    // each frame's time, the first (startup) left out
};
static Benchmark benchmark;

// The soak test (--soak): long, varied running, to show that the memory and the chunks loaded stay flat
struct Soak {
	float minutes = 0.0f;
	float nextTeleport = 120.0f, nextMaze = 300.0f, nextLog = 0.0f;    // in seconds of game time
	double firstMegabytes = 0.0, mostMegabytes = 0.0;
	int mostChunks = 0, slowFrames = 0;
	double slowest = 0.0;
};
static Soak soak;

// The resize test (--resize-test): the picture changes size every 20 frames, through sizes a window can be dragged to,
// odd ones and a single pixel among them, and back; any OpenGL error fails it
struct ResizeTest {
	bool on = false;
	int errors = 0;
};
static ResizeTest resizeTest;
static const glm::ivec2 resizeTestSizes[] = { glm::ivec2(1280, 720), glm::ivec2(640, 360), glm::ivec2(1917, 1083), glm::ivec2(320, 200),
	glm::ivec2(2560, 1440), glm::ivec2(64, 36), glm::ivec2(1, 1), glm::ivec2(1001, 333), glm::ivec2(1280, 720) };
static const int resizeTestFrames = 20;    // drawn at each size

// The flythrough (--demo): the camera flies through the showcase level on its own, as its script says
struct Demo {
	bool on = false;
	const char *shotsFolder = NULL;    // --demo-shots: where the picture of every second goes
	float time = 0.0f;                 // seconds into the flight
	size_t nextAction = 0;             // the first of the script's actions still to come
	bool hollowSent = false;           // until the script sends the Hollow, the director stays still
	float lifeLeft = 0.0f;             // seconds of the Hollow's life not stepped yet, less than a step
};
static Demo demo;

// The key that the flythrough's script presses: a digit, F or P
static int DemoKey(const std::string &name)
{
	if (name == "F") return GLFW_KEY_F;
	if (name == "P") return GLFW_KEY_P;
	return GLFW_KEY_0 + (name[0] - '0');
}

// The debug view with a name, as --view takes it; View::count if there is none
static View ViewNamed(const std::string &name)
{
	int view = 0;
	while (view < (int)View::count && name != ViewName((View)view)) ++view;
	return (View)view;
}

// The program's resident memory in megabytes, from /proc on Linux (0 elsewhere)
static double ResidentMegabytes()
{
#ifdef __linux__
	std::ifstream statm("/proc/self/statm");
	long pages = 0, resident = 0;
	statm >> pages >> resident;
	return resident * (double)sysconf(_SC_PAGESIZE) / (1024.0 * 1024.0);
#else
	return 0.0;
#endif
}

// Named viewpoints, so that a screenshot can be taken again from exactly the same place. They are measured in metres
// from the corner of the spawn chunk, where the showcase room fills [0, 10] x [0, 10] m whatever the seed;
// the others are chosen in the maze of the default seed, 1. The program starts from "start" unless --pose names another.
struct Pose {
	const char *name;
	float x, z;                  // where the player stands, in metres
	float yawDegrees, pitchDegrees;
	bool monster = false;        // whether the Hollow is there from the start, and where it stands and faces
	float monsterX = 0.0f, monsterZ = 0.0f, monsterYawDegrees = 0.0f;    // (yaw 0 faces +z)
};
static const Pose poses[] = {
	{ "start",    8.4f,  8.4f,  -45.0f, 0.0f },    // in the showcase room, looking at its far corner
	{ "lily",     6.35f, 6.3f,  -45.0f, -30.0f },  // close to the showcase room's glass lily, looking down at it
	{ "corridor", 48.0f, 41.25f, 90.0f, 0.0f },    // at the end of a corridor in chunk (1, 1), looking along it
	{ "pool",    562.5f, 13.75f, 39.0f, -12.0f },  // in a big room of the Flooded Tiles, in chunk (14, 0)
	{ "dark",   -128.75f, 1.25f, -90.0f, -5.0f },  // in a corridor of dead panels in the Dark Sector, in chunk (-4, 0)
	{ "pillars", -33.75f, 8.75f, 90.0f, -10.0f },  // in the Pillar Hall next to the spawn chunk, in chunk (-1, 0)
	{ "props",   36.25f, 2.0f,  160.0f, -12.0f },  // cardboard boxes and a vending machine in chunk (0, 0)
	{ "plants",  56.25f, -231.25f, -122.0f, 8.0f },   // a watcher bloom and tendrils in the Overgrowth, in chunk (1, -6)
	{ "moths",    6.3f,  3.2f,    0.0f, 20.0f },   // under a swarm of moths round a panel of the showcase room
	{ "hollow",   7.5f,  2.8f, -102.0f, -4.0f, true, 2.5f, 4.3f, -90.0f },    // the Hollow in the showcase room, its back
	                                                                            // to the player, facing the west wall's
	                                                                            // mirror, with its reflection beside it
};

static const Pose *FindPose(const std::string &name) {
	for (const Pose &pose : poses) {
		if (name == pose.name) return &pose;
	}
	return NULL;
}

// Put the player in the middle of the cell they are in, or of the nearest cell beside a pool if they are over one.
// Walls stand only on cell edges and pillars only at cell corners, so the middle of a cell is always free:
// after a teleport, or in a new maze, the player is never in a wall. `origin` is the chunk that positions are
// measured from; its layout is built here, as it may not be loaded yet.
static void MoveToCellMiddle(Player &p, uint64_t seed, ChunkCoord origin) {
	glm::ivec2 cell((int)std::floor(p.position.x / cellSize), (int)std::floor(p.position.z / cellSize));
	glm::ivec2 chunk((int)FloorDiv(cell.x, chunkCells), (int)FloorDiv(cell.y, chunkCells));
	ChunkLayout layout = GenerateChunk(seed, ChunkCoord{ origin.x + chunk.x, origin.z + chunk.y });
	cell = chunk * chunkCells + NearestDryCell(layout, cell - chunk * chunkCells);
	p.position.x = (cell.x + 0.5f) * cellSize;
	p.position.z = (cell.y + 0.5f) * cellSize;
	p.velocity = glm::vec3(0.0f);
}

// A camera path through the maze, at eye height: from `from` through the cells of the route that A* finds to each
// waypoint in turn (all in metres from the origin). A straight stretch keeps every third cell's middle, besides the cells
// where the route turns, so that the spline (app/camera_path.h) turns where the route does, and runs straight between.
static CameraPath PathThroughMaze(const Maze &maze, glm::vec3 from, const std::vector<glm::vec2> &waypoints)
{
	std::vector<glm::ivec2> cells(1, Maze::CellOf(glm::vec2(from.x, from.z)));
	for (glm::vec2 waypoint : waypoints)
	{
		std::vector<glm::ivec2> leg = maze.findPath(cells.back(), Maze::CellOf(waypoint), 5000);
		if (leg.size() < 2) continue;
		cells.insert(cells.end(), leg.begin() + 1, leg.end());
	}
	std::vector<glm::vec3> points(1, glm::vec3(from.x, eyeHeight, from.z));
	for (size_t i = 1; i < cells.size(); ++i)
	{
		const bool last = i + 1 == cells.size();
		const bool turn = !last && cells[i] - cells[i - 1] != cells[i + 1] - cells[i];
		if (!last && !turn && i % 3 != 0) continue;
		const glm::vec2 middle = Maze::Middle(cells[i]);
		points.push_back(glm::vec3(middle.x, eyeHeight, middle.y));
	}
	return CameraPath(points);
}

// A camera path from `from` to the farthest cell that can be walked to within 40 steps
static CameraPath PathToFarCell(const Maze &maze, glm::vec3 from)
{
	std::vector<std::pair<glm::ivec2, int>> cells;
	maze.reach(Maze::CellOf(glm::vec2(from.x, from.z)), 40, cells);    // nearest first
	if (cells.size() < 2) return CameraPath();
	return PathThroughMaze(maze, from, std::vector<glm::vec2>(1, Maze::Middle(cells.back().first)));
}

// Save the picture in the frame buffer that is bound now as a PNG file.
// OpenGL's first row is the bottom one and a PNG's is the top one, so stb_image_write flips the rows.
static bool SaveScreenshot(const char *path, int width, int height) {
	std::vector<uint8_t> pixels(width * height * 3);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);    // rows packed tightly, not padded to a multiple of 4 bytes
	glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
	stbi_flip_vertically_on_write(1);
	if (!stbi_write_png(path, width, height, 3, pixels.data(), width * 3)) {
		std::cerr << "Failed to save the screenshot " << path << std::endl;
		return false;
	}
	std::cout << "Saved the screenshot " << path << std::endl;
	return true;
}

// For --rt-compare: the lighting pass's HDR picture against the same picture traced and shaded on the CPU, compared
// by luminance. Prints how far apart they are, and saves the GPU's picture, the CPU's, and where they differ (red where
// the CPU's is brighter, blue where darker, full at 25% apart) side by side as a PNG file.
static bool CompareWithCpu(Renderer &renderer, const char *path, int width, int height)
{
	std::vector<glm::vec3> gpu, cpu;
	renderer.readHdr(gpu);
	auto start = std::chrono::steady_clock::now();
	renderer.specular().renderDirect(width, height, cpu);
	double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

	auto luminance = [](glm::vec3 c) { return glm::dot(c, glm::vec3(0.2126f, 0.7152f, 0.0722f)); };
	const size_t count = gpu.size();
	double sumGpu = 0.0, sumCpu = 0.0, sumError = 0.0;
	size_t over5 = 0, over20 = 0;
	std::vector<float> relative(count);
	for (size_t i = 0; i < count; ++i)
	{
		float g = luminance(gpu[i]), c = luminance(cpu[i]);
		sumGpu += g;
		sumCpu += c;
		sumError += std::fabs(c - g);
		relative[i] = (c - g) / (g + 0.01f);    // dark pixels are not judged by tiny differences
		if (std::fabs(relative[i]) > 0.05f) ++over5;
		if (std::fabs(relative[i]) > 0.20f) ++over20;
	}
	std::cout << std::fixed << std::setprecision(2) << "Traced and shaded " << width << " x " << height << " pixels on the CPU in "
		<< seconds << " s. Against the GPU's picture: mean difference " << 100.0 * sumError / sumGpu
		<< "% of the mean luminance; the CPU's is " << 100.0 * (sumCpu / sumGpu - 1.0) << "% brighter overall; "
		<< 100.0 * over5 / count << "% of pixels differ by more than 5%, " << 100.0 * over20 / count << "% by more than 20%"
		<< std::endl;

	// The same exposure for both, putting their mean luminance at mid-grey, then gamma
	const float exposure = 0.18f * (float)count / (float)sumGpu;
	auto toByte = [](float v) { return (uint8_t)(255.0f * std::pow(glm::clamp(v, 0.0f, 1.0f), 1.0f / 2.2f) + 0.5f); };
	std::vector<uint8_t> image((size_t)3 * width * height * 3);
	for (int y = 0; y < height; ++y)
	{
		for (int x = 0; x < width; ++x)
		{
			size_t i = (size_t)y * width + x;
			glm::vec3 panels[3] = {
				glm::vec3(1.0f) - glm::exp(-gpu[i] * exposure),
				glm::vec3(1.0f) - glm::exp(-cpu[i] * exposure),
				relative[i] > 0.0f ? glm::vec3(glm::min(1.0f, 4.0f * relative[i]), 0.0f, 0.0f) : glm::vec3(0.0f, 0.0f, glm::min(1.0f, -4.0f * relative[i])),
			};
			for (int p = 0; p < 3; ++p)
			{
				uint8_t *out = &image[((size_t)y * 3 * width + p * width + x) * 3];
				for (int k = 0; k < 3; ++k) out[k] = toByte(panels[p][k]);
			}
		}
	}
	stbi_flip_vertically_on_write(1);
	if (!stbi_write_png(path, 3 * width, height, 3, image.data(), 3 * width * 3))
	{
		std::cerr << "Failed to save the comparison " << path << std::endl;
		return false;
	}
	std::cout << "Saved the comparison " << path << " (the GPU's picture, the CPU's, and their difference)" << std::endl;
	return true;
}

int main(int argc, char **argv)
{
	// Developer options (see the top of this file)
	uint64_t seed = 1;
	const Pose *pose = &poses[0];
	const char *screenshotFile = NULL;
	int screenshotFrames = 1;
	bool compareWithCpu = false;    // --rt-compare: the screenshot is a comparison
	const char *soundFile = NULL;
	for (int i = 1; i < argc; ++i)
	{
		std::string arg = argv[i];
		if (arg == "--seed" && i + 1 < argc) seed = std::strtoull(argv[++i], NULL, 10);
		else if (arg == "--pose" && i + 1 < argc)
		{
			pose = FindPose(argv[++i]);
			if (pose == NULL)
			{
				std::cerr << "Unknown pose " << argv[i] << ". The poses are:";
				for (const Pose &p : poses) std::cerr << " " << p.name;
				std::cerr << std::endl;
				return 1;
			}
		}
		else if (arg == "--view" && i + 1 < argc)
		{
			std::string name = argv[++i];
			int view = 0;
			while (view < (int)View::count && name != ViewName((View)view)) ++view;
			if (view == (int)View::count)
			{
				std::cerr << "Unknown view " << name << ". The views are:";
				for (int v = 0; v < (int)View::count; ++v) std::cerr << " " << ViewName((View)v);
				std::cerr << std::endl;
				return 1;
			}
			renderSettings.view = (View)view;
		}
		else if (arg == "--flashlight") renderSettings.flashlight = true;
		else if (arg == "--ao" && i + 1 < argc)
		{
			std::string name = argv[++i];
			int occlusion = 0;
			while (occlusion < (int)Occlusion::count && name != OcclusionName((Occlusion)occlusion)) ++occlusion;
			if (occlusion == (int)Occlusion::count)
			{
				std::cerr << "Unknown ambient occlusion " << name << ". The choices are:";
				for (int o = 0; o < (int)Occlusion::count; ++o) std::cerr << " " << OcclusionName((Occlusion)o);
				std::cerr << std::endl;
				return 1;
			}
			renderSettings.occlusion = (Occlusion)occlusion;
		}
		else if (arg == "--bloom" && i + 1 < argc && (std::string(argv[i + 1]) == "on" || std::string(argv[i + 1]) == "off"))
			renderSettings.bloom = std::string(argv[++i]) == "on";
		else if (arg == "--gi" && i + 1 < argc && (std::string(argv[i + 1]) == "on" || std::string(argv[i + 1]) == "off"))
			renderSettings.gi = std::string(argv[++i]) == "on";
		else if (arg == "--rt" && i + 1 < argc && (std::string(argv[i + 1]) == "on" || std::string(argv[i + 1]) == "off"))
			renderSettings.rayTracing = std::string(argv[++i]) == "on";
		else if (arg == "--screenshot" && i + 1 < argc) screenshotFile = argv[++i];
		else if (arg == "--rt-compare" && i + 1 < argc)
		{
			screenshotFile = argv[++i];
			compareWithCpu = true;
		}
		else if (arg == "--frames" && i + 1 < argc && std::atoi(argv[i + 1]) > 0) screenshotFrames = std::atoi(argv[++i]);
		else if (arg == "--flight-test") flight.on = true;
		else if (arg == "--resize-test") resizeTest.on = true;
		else if (arg == "--benchmark" && i + 1 < argc) benchmark.file = argv[++i];
		else if (arg == "--soak" && i + 1 < argc && std::atof(argv[i + 1]) > 0.0) soak.minutes = (float)std::atof(argv[++i]);
		else if (arg == "--stats") showStats = true;
		else if (arg == "--mute") muted = true;
		else if (arg == "--sound-file" && i + 1 < argc) soundFile = argv[++i];
		else if (arg == "--demo") demo.on = true;
		else if (arg == "--demo-shots" && i + 1 < argc)
		{
			demo.on = true;
			demo.shotsFolder = argv[++i];
		}
		else
		{
			std::cerr << "Usage: backrooms [--seed n] [--pose name] [--view name] [--flashlight] [--ao name] [--bloom on|off] [--gi on|off] [--rt on|off] [--screenshot file.png [--frames n]] [--rt-compare file.png [--frames n]] [--flight-test] [--resize-test] [--benchmark file.csv] [--soak minutes] [--stats] [--mute] [--sound-file file.wav] [--demo] [--demo-shots folder]" << std::endl;
			return 1;
		}
	}
	if (soundFile != NULL && screenshotFile == NULL && !flight.on)
	{
		std::cerr << "--sound-file needs --screenshot or --flight-test, which draw in step with the sound" << std::endl;
		return 1;
	}
	if (benchmark.file != NULL)
	{
		benchmark.csv.open(benchmark.file);
		if (!benchmark.csv)
		{
			std::cerr << "Could not write " << benchmark.file << std::endl;
			return 1;
		}
		// One line a frame: its number, the game time, the whole frame's time, each GPU pass's time (in the frame three
		// frames earlier, whose timer answers have come) and the ray tracer's time on the CPU, all in milliseconds
		benchmark.csv << "frame,seconds,frame_ms";
		for (int pass = 0; pass < GpuTimers::passCount; ++pass)
		{
			std::string name = GpuTimers::Name((GpuTimers::Pass)pass);
			for (char &c : name) c = c == ' ' || c == '-' ? '_' : (char)std::tolower(c);    // "G-buffer" as g_buffer
			benchmark.csv << ",gpu_" << name << "_ms";
		}
		benchmark.csv << ",ray_tracing_ms\n";
	}

	if (compareWithCpu)
	{
		renderSettings.occlusion = Occlusion::Off;
		renderSettings.rayTracing = false;
	}

	// The flythrough's level and script. The maze generator builds the level's chunks from the level from now on, so it
	// is put in use before the world starts building chunks.
	Showcase showcase;
	Flythrough flythrough;
	if (demo.on)
	{
		std::string error;
		if (!showcase.load(PROJECT_DIR "/assets/demo/showcase.txt", error) || !flythrough.load(PROJECT_DIR "/assets/demo/flythrough.txt", error))
		{
			std::cerr << error << std::endl;
			return 1;
		}
		for (const Flythrough::Action &action : flythrough.actions())
		{
			if (action.kind == Flythrough::Action::ShowView && ViewNamed(action.name) == View::count)
			{
				std::cerr << "The flythrough's script names a view that does not exist: " << action.name << std::endl;
				return 1;
			}
		}
		UseShowcase(&showcase);
		std::cout << "Flythrough: " << flythrough.length() << " s through the showcase level (Esc stops it)" << std::endl;
	}

	// Initialise GLFW
	if (!glfwInit())
	{
		std::cerr << "Failed to initialize GLFW." << std::endl;
		return -1;
	}

	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
	glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE); // For MacOS
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

	// A screenshot and the tests are drawn in a hidden window, so nothing appears on the screen
	const bool hidden = screenshotFile != NULL || flight.on || resizeTest.on || benchmark.file != NULL || soak.minutes > 0.0f || demo.shotsFolder != NULL;
	if (hidden) glfwWindowHint(GLFW_VISIBLE, GL_FALSE);

	// Open a window and create its OpenGL context
	window = glfwCreateWindow(windowWidth, windowHeight, "Eternal Backrooms", NULL, NULL);
	if (window == NULL)
	{
		std::cerr << "Failed to open a GLFW window." << std::endl;
		glfwTerminate();
		return -1;
	}
	glfwMakeContextCurrent(window);

	// A hidden window is on no screen, so the X server has no real vertical blank for it and paces its buffer swaps
	// with a slow stand-in clock instead. So a hidden window does not wait for the vertical blank.
	if (hidden) glfwSwapInterval(0);

	// Ensure we can capture the escape key being pressed below
	glfwSetInputMode(window, GLFW_STICKY_KEYS, GL_TRUE);
	glfwSetKeyCallback(window, key_callback);

	// Capture the mouse for looking around, except in a hidden window, which takes no input
	if (!hidden)
	{
		SetMouseCaptured(true);
		std::cout << "Controls: W/S or Up/Down walk, Left/Right turn, A/D step sideways, mouse look, Shift run, F1 help with every key, Esc quit" << std::endl;
	}

	// Load OpenGL functions, gladLoadGL returns the loaded version, 0 on error.
	int version = gladLoadGL(glfwGetProcAddress);
	if (version == 0)
	{
		std::cerr << "Failed to initialize OpenGL context." << std::endl;
		return -1;
	}

	// The monster's model. Without it the maze is still there, but nothing hunts in it.
	SkinnedModel monsterModel;
	std::string modelError;
	const bool monsterLoaded = LoadSkinnedModel(PROJECT_DIR "/assets/models/monster.glb", monsterModel, modelError);
	if (!monsterLoaded) std::cerr << "Warning: could not load the monster's model, assets/models/monster.glb: " << modelError << std::endl;

	// The renderer: shaders, materials and render targets; and the text over the picture
	std::unique_ptr<Renderer> renderer(new Renderer(monsterModel));
	std::unique_ptr<Overlay> overlay(new Overlay());

	// The Hollow, and the director that sends it
	Monster monster(monsterModel);
	Director director(seed);
	Monster::State lastState = Monster::State::Absent;
	Director::Phase lastPhase = Director::Phase::Quiet;
	std::mt19937_64 wakeRandom(seed);    // where the player wakes after being caught

	// The living plants, and their meshes, which the renderer holds; and the moths round the lights
	Plants plants;
	Moths moths(seed);
	const PlantMesh tendrilMesh = Tendril::MakeMesh(), bloomBody = WatcherBloom::MakeBody(), bloomEye = WatcherBloom::MakeEye();
	const int tendrilMeshNumber = renderer->addSkinnedMesh(tendrilMesh.vertices, tendrilMesh.indices);
	const int bloomBodyNumber = renderer->addSkinnedMesh(bloomBody.vertices, bloomBody.indices);
	const int bloomEyeNumber = renderer->addSkinnedMesh(bloomEye.vertices, bloomEye.indices);

	// The sound: from the speakers, unless the window is hidden. Then the flight test mixes it for a null device, which
	// plays nothing but takes the mix in real time like the speakers, so that the mixing thread's load is measured;
	// --sound-file mixes it in step with the frames, into a WAV file; and a screenshot has none.
	std::unique_ptr<Audio> audio;
	std::unique_ptr<Soundscape> soundscape;
	if (!hidden || soundFile != NULL || flight.on)
	{
		audio.reset(new Audio(soundFile != NULL ? Audio::Output::Offline : hidden ? Audio::Output::Null : Audio::Output::Speakers));
		soundscape.reset(new Soundscape(*audio, PROJECT_DIR "/assets/audio"));
	}

	// The maze, and the player at the chosen viewpoint, measured from the corner of the spawn chunk
	std::unique_ptr<World> world(new World(seed));
	const Maze maze([&](glm::ivec2 chunk) { return world->layoutAt(ChunkCoord{ world->origin().x + chunk.x, world->origin().z + chunk.y }); });
	player.position = glm::vec3(pose->x, eyeHeight, pose->z);
	camera.yaw = glm::radians(pose->yawDegrees);
	camera.pitch = glm::radians(pose->pitchDegrees);
	if (pose->monster && monsterLoaded) director.spawnNow(monster, glm::vec2(pose->monsterX, pose->monsterZ), glm::radians(pose->monsterYawDegrees));
	std::vector<Rect> nearbyWalls;

	// Where the scene is drawn: normally the window (frame buffer 0).
	// A hidden window draws into an FBO of the same size instead: OpenGL does not promise to keep
	// the pixels of a window that is not on the screen, but an FBO's pixels can always be read back.
	GLuint sceneFBO = 0, sceneColorBuffer = 0, sceneDepthBuffer = 0;
	if (hidden)
	{
		int width, height;
		glfwGetFramebufferSize(window, &width, &height);
		glGenRenderbuffers(1, &sceneColorBuffer);
		glBindRenderbuffer(GL_RENDERBUFFER, sceneColorBuffer);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
		glGenRenderbuffers(1, &sceneDepthBuffer);
		glBindRenderbuffer(GL_RENDERBUFFER, sceneDepthBuffer);
		glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
		glGenFramebuffers(1, &sceneFBO);
		glBindFramebuffer(GL_FRAMEBUFFER, sceneFBO);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, sceneColorBuffer);
		glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, sceneDepthBuffer);
		if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		{
			std::cerr << "Screenshot FBO is not complete." << std::endl;
		}
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
	}

	// The camera path, when one is playing: how far along it the camera is, how fast it goes, and how far the origin
	// has moved since it was made (the path's points stay where they were made)
	CameraPath cameraPath;
	bool onPath = false;
	float pathDistance = 0.0f, pathSpeed = 1.5f;
	glm::vec2 pathShift(0.0f);

	int framesDrawn = 0;    // for --screenshot
	long frameNumber = 0;   // every frame, from 0
	int exitCode = 0;
	float shownFps = 0.0f, shownSoundLoad = 0.0f, shownProbeUpdates = 0.0f, shownProbeRays = 0.0f;    // as last measured for the title, for the stats
	float simulatedTime = 0.0f;    // seconds of game time, for the flickering panels
	float fTime = 0.0f;			// Time for measuring fps
	unsigned long frames = 0;
	uint64_t titleProbeUpdates = 0, titleProbeRays = 0;    // the light probes' counts at the title's last update
	double lastTime = glfwGetTime();
	do
	{
		// The window can be resized, so the size of its frame buffer is read every frame.
		// While the window is minimised that size can be 0: then wait for an event instead of drawing.
		int width, height;
		glfwGetFramebufferSize(window, &width, &height);
		if (width == 0 || height == 0)
		{
			glfwWaitEvents();
			continue;
		}

		// The resize test draws at its sizes in turn instead of the window's, into the hidden window's FBO made that size
		if (resizeTest.on)
		{
			const int step = (int)(frameNumber / resizeTestFrames);
			if (step == (int)(sizeof(resizeTestSizes) / sizeof(resizeTestSizes[0])))
			{
				glfwSetWindowShouldClose(window, GL_TRUE);
				continue;
			}
			width = resizeTestSizes[step].x;
			height = resizeTestSizes[step].y;
			if (frameNumber % resizeTestFrames == 0)
			{
				std::cout << "Resize test: drawing at " << width << " x " << height << std::endl;
				glBindRenderbuffer(GL_RENDERBUFFER, sceneColorBuffer);
				glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width, height);
				glBindRenderbuffer(GL_RENDERBUFFER, sceneDepthBuffer);
				glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, width, height);
			}
		}

		double now = glfwGetTime();
		float frameTime = (float)(now - lastTime);     // real time since the last frame
		lastTime = now;

		// Time step for moving and turning. A hidden window steps a fixed 1/60 s per frame, so the same command
		// always gives the same result; otherwise it is the real frame time, at most 0.1 s, so a stall is no jump.
		float deltaTime = hidden ? 1.0f / 60.0f : glm::min(frameTime, 0.1f);
		// While time is paused (key P), the maze's life stands still, but the player can still move
		const float lifeTime = paused ? 0.0f : deltaTime;
		simulatedTime += lifeTime;

		// The soak test: a teleport every 2 minutes and a new maze every 5, and every 30 s a line on the memory used
		if (soak.minutes > 0.0f)
		{
			if (simulatedTime >= soak.nextTeleport)
			{
				soak.nextTeleport += 120.0f;
				teleportPressed = true;
			}
			if (simulatedTime >= soak.nextMaze)
			{
				soak.nextMaze += 300.0f;
				newSeedPressed = true;
			}
			if (simulatedTime >= soak.nextLog)
			{
				soak.nextLog += 30.0f;
				const double megabytes = ResidentMegabytes();
				if (soak.firstMegabytes == 0.0) soak.firstMegabytes = megabytes;
				soak.mostMegabytes = std::max(soak.mostMegabytes, megabytes);
				soak.mostChunks = std::max(soak.mostChunks, world->chunksLoaded());
				std::cout << std::fixed << std::setprecision(1) << "Soak at " << simulatedTime / 60.0f << " min: " << megabytes
				          << " MB in memory, " << world->chunksLoaded() << " chunks loaded (" << world->chunksBuilt() << " built, "
				          << world->chunksFreed() << " freed), slowest frame so far " << soak.slowest * 1000.0 << " ms" << std::endl;
			}
			if (simulatedTime >= 60.0f * soak.minutes)
			{
				std::cout << "Soak test: " << soak.minutes << " minutes of game time. Memory " << soak.firstMegabytes << " MB at the start, "
				          << ResidentMegabytes() << " MB at the end, " << soak.mostMegabytes << " MB at most; at most " << soak.mostChunks
				          << " chunks loaded; frames over 50 ms: " << soak.slowFrames << std::endl;
				glfwSetWindowShouldClose(window, GL_TRUE);
			}
		}

		// The flight test presses T after 2 minutes of flying, and G 5 s later
		if (flight.on && !flight.teleported && simulatedTime >= flight.teleportAt)
		{
			flight.teleported = true;
			teleportPressed = true;
		}
		if (flight.on && !flight.newMaze && simulatedTime >= flight.newMazeAt)
		{
			flight.newMaze = true;
			newSeedPressed = true;
		}

		// Teleport: the same place in its chunk, 25,000 chunks further east
		if (teleportPressed)
		{
			teleportPressed = false;
			ChunkCoord to = world->origin();
			to.x += teleportChunks;
			world->setOrigin(to);
			glm::vec3 before = player.position;
			MoveToCellMiddle(player, world->seed(), to);
			director.startOver(monster);
			onPath = false;
			std::cout << "Teleported 1,000,000 m east, to chunk (" << to.x << ", " << to.z << "). In its chunk, the player moved from ("
			          << before.x << ", " << before.z << ") m to the middle of the cell, (" << player.position.x << ", " << player.position.z << ") m" << std::endl;
		}
		if (newSeedPressed)
		{
			newSeedPressed = false;
			std::random_device random;
			uint64_t newSeed = ((uint64_t)random() << 32) | random();
			world->setSeed(newSeed);
			MoveToCellMiddle(player, newSeed, world->origin());
			director.startOver(monster);
			plants = Plants();         // the new maze's plants and moths start afresh,
			moths = Moths(newSeed);    // the moths chosen by the new seed
			onPath = false;
			std::cout << "A new maze, from seed " << newSeed << std::endl;
		}

		// Floating origin: once the player has walked into another chunk, that chunk becomes the origin,
		// and the player moves back by whole chunks, so their position stays within [0, 40) m
		int64_t chunksX = (int64_t)std::floor(player.position.x / chunkSize);
		int64_t chunksZ = (int64_t)std::floor(player.position.z / chunkSize);
		if (chunksX != 0 || chunksZ != 0)
		{
			ChunkCoord origin = world->origin();
			world->setOrigin(ChunkCoord{ origin.x + chunksX, origin.z + chunksZ });
			const glm::vec2 shift = glm::vec2((float)chunksX, (float)chunksZ) * chunkSize;
			player.position -= glm::vec3(shift.x, 0.0f, shift.y);
			monster.shift(shift);
			director.shift(shift);
			pathShift += shift;
			++flight.bordersCrossed;
		}

		// Build, upload and free chunks around the player. A screenshot builds everything in sight at once, as the
		// benchmark and the flythrough do in their first frame.
		world->update(screenshotFile != NULL || ((benchmark.file != NULL || demo.on) && frameNumber == 0));

		// The camera path: C starts one to a far cell, or stops the one playing; the benchmark walks its route once
		// from the first frame; the soak test runs from one far cell to the next
		if (cameraPathPressed)
		{
			cameraPathPressed = false;
			onPath = !onPath;
			if (onPath) cameraPath = PathToFarCell(maze, player.position);
			onPath = onPath && !cameraPath.empty();
			Caption(onPath ? "Camera path: a Catmull-Rom spline through the cells of an A* route" : "Camera path: off");
			pathSpeed = 1.5f;
			pathDistance = 0.0f;
			pathShift = glm::vec2(0.0f);
		}
		if (benchmark.file != NULL && frameNumber == 0)
		{
			const Pose *corridor = FindPose("corridor"), *props = FindPose("props");
			cameraPath = PathThroughMaze(maze, player.position, { glm::vec2(corridor->x, corridor->z), glm::vec2(props->x, props->z), glm::vec2(pose->x, pose->z) });
			std::cout << "Benchmark: walking " << cameraPath.length() << " m at 1.4 m/s" << std::endl;
			onPath = true;
			pathSpeed = walkSpeed;
			pathDistance = 0.0f;
			pathShift = glm::vec2(0.0f);
		}
		if (soak.minutes > 0.0f && !onPath)
		{
			cameraPath = PathToFarCell(maze, player.position);
			onPath = !cameraPath.empty();
			pathSpeed = runSpeed;
			pathDistance = 0.0f;
			pathShift = glm::vec2(0.0f);
		}

		// Look around: Left / Right turn at a steady speed, and the mouse turns by how far it moved
		float turnKeys = (KeyDown(GLFW_KEY_RIGHT) ? 1.0f : 0.0f) - (KeyDown(GLFW_KEY_LEFT) ? 1.0f : 0.0f);
		camera.turn(turnSpeed * turnKeys * deltaTime, 0.0f);
		double cursorX, cursorY;
		glfwGetCursorPos(window, &cursorX, &cursorY);
		if (mouseCaptured && glfwGetWindowAttrib(window, GLFW_FOCUSED))
		{
			// Moving the mouse right turns right; moving it up (smaller y) looks up
			camera.turn(mouseSensitivity * (float)(cursorX - lastCursorX), -mouseSensitivity * (float)(cursorY - lastCursorY));
		}
		lastCursorX = cursorX;
		lastCursorY = cursorY;

		// Walk the way the camera faces, sliding along the walls near the player; the player then puts the camera at its eye
		PlayerInput input;
		input.forward = (KeyDown(GLFW_KEY_W) || KeyDown(GLFW_KEY_UP) ? 1.0f : 0.0f)
			- (KeyDown(GLFW_KEY_S) || KeyDown(GLFW_KEY_DOWN) ? 1.0f : 0.0f);
		input.strafe = (KeyDown(GLFW_KEY_D) ? 1.0f : 0.0f) - (KeyDown(GLFW_KEY_A) ? 1.0f : 0.0f);
		input.run = KeyDown(GLFW_KEY_LEFT_SHIFT) || KeyDown(GLFW_KEY_RIGHT_SHIFT);
		if (flight.on)
		{
			// Noclip at full speed (7 m/s), heading east and weaving gently from side to side
			player.noclip = true;
			input.forward = 1.0f;
			input.strafe = 0.0f;
			input.run = true;
			camera.yaw = glm::radians(90.0f) + 0.6f * std::sin(0.2f * simulatedTime);
			camera.pitch = 0.0f;
		}
		if (demo.on)
		{
			// The flythrough: what its script does by now, then the camera where its flight has it, the player with it.
			// The script measures from the level's corner, the corner of chunk (0, 0), wherever the origin has moved.
			const glm::vec3 level = world->offsetOf(ChunkCoord{ 0, 0 });
			const std::vector<Flythrough::Action> &actions = flythrough.actions();
			for (; demo.nextAction < actions.size() && actions[demo.nextAction].time <= demo.time; ++demo.nextAction)
			{
				const Flythrough::Action &action = actions[demo.nextAction];
				if (action.kind == Flythrough::Action::PressKey) key_callback(window, DemoKey(action.name), 0, GLFW_PRESS, 0);
				else if (action.kind == Flythrough::Action::ShowView) renderSettings.view = ViewNamed(action.name);
				else if (action.kind == Flythrough::Action::SendHollow && monsterLoaded)
				{
					director.spawnNow(monster, action.at + glm::vec2(level.x, level.z), action.yaw);
					demo.hollowSent = true;
				}
				else if (action.kind == Flythrough::Action::End)
				{
					std::cout << "Flythrough: the end, after " << demo.time << " s" << std::endl;
					glfwSetWindowShouldClose(window, GL_TRUE);
				}
			}
			const glm::vec3 eye = level + flythrough.eye(demo.time), toLook = level + flythrough.look(demo.time) - eye;
			if (glm::length(toLook) > 1e-3f)
			{
				camera.yaw = std::atan2(toLook.x, -toLook.z);
				camera.pitch = std::asin(glm::clamp(toLook.y / glm::length(toLook), -0.99f, 0.99f));
			}
			camera.position = eye;
			player.position = eye;
			player.velocity = (level + flythrough.eye(demo.time + 0.1f) - eye) / 0.1f;
		}
		else if (onPath)
		{
			// On the camera path, the camera glides along the spline and looks 2.5 m ahead along it, as smooth as the
			// curve; the player goes with it
			pathDistance += pathSpeed * deltaTime;
			const glm::vec3 eye = cameraPath.at(pathDistance) - glm::vec3(pathShift.x, 0.0f, pathShift.y);
			const glm::vec3 look = cameraPath.lookAt(pathDistance, 2.5f);
			camera.yaw = std::atan2(look.x, -look.z);
			camera.pitch = 0.0f;
			camera.position = eye;
			player.position = eye;
			player.velocity = look * pathSpeed;
			if (pathDistance >= cameraPath.length())
			{
				onPath = false;
				if (benchmark.file != NULL) glfwSetWindowShouldClose(window, GL_TRUE);
				else if (soak.minutes <= 0.0f) Caption("Camera path: the end");
			}
		}
		else
		{
			world->wallsNear(glm::vec2(player.position.x, player.position.z), 3.0f, nearbyWalls);
			player.update(input, camera, deltaTime, nearbyWalls);
		}

		// The Hollow hears the player's footsteps (none in noclip, which flies), and the director sends it and takes it away
		if (monsterLoaded)
		{
			const float speed = glm::length(glm::vec2(player.velocity.x, player.velocity.z));
			const Footsteps footsteps = player.noclip || onPath || demo.on || speed < 0.3f ? Footsteps::Silent : speed > 2.5f ? Footsteps::Running : Footsteps::Walking;
			const glm::vec2 standing(player.position.x, player.position.z);
			if (callHollowPressed)
			{
				callHollowPressed = false;
				const bool coming = director.phase() == Director::Phase::Quiet;
				director.callNow();
				Caption(coming ? "The Hollow is coming: first an omen, the lights failing where it will be" : "The Hollow is on its way or here already");
			}
			// In the flythrough, the Hollow and the director live in steps of exactly 1/60 s, whatever the frame rate, so the
			// Hollow does the same in every run as in the hidden run (--demo-shots) the script was timed by: its thoughts
			// come every 0.5 s of its steps, and frames of other lengths would move them. The director waits for the
			// script to send the Hollow.
			int steps = 1;
			float step = lifeTime;
			if (demo.on)
			{
				step = 1.0f / 60.0f;
				demo.lifeLeft += lifeTime;
				steps = (int)std::floor(demo.lifeLeft / step + 1e-3f);
				demo.lifeLeft = std::max(demo.lifeLeft - steps * step, 0.0f);
			}
			for (int i = 0; i < steps; ++i)
			{
				monster.update(maze, standing, footsteps, step);
				if (!demo.on || demo.hollowSent) director.update(maze, monster, standing, glm::vec2(camera.forward().x, camera.forward().z), step);
			}
			if (director.phase() != lastPhase)
			{
				const char *phases[] = { "quiet", "an omen: the lights fail somewhere near", "the Hollow is here", "caught" };
				std::cout << "Director: " << phases[(int)director.phase()] << std::endl;
				lastPhase = director.phase();
			}
			if (monster.state() != lastState)
			{
				if (monster.present()) std::cout << "The Hollow is " << Monster::StateName(monster.state()) << std::endl;
				lastState = monster.state();
			}
		}

		// Caught: in the black, the player wakes somewhere else in the maze, 100 to 1,000 chunks away in any direction
		if (director.wakeNow())
		{
			std::uniform_real_distribution<float> unit(0.0f, 1.0f);
			const float angle = 6.2831853f * unit(wakeRandom), chunks = 100.0f + 900.0f * unit(wakeRandom);
			ChunkCoord to = world->origin();
			to.x += (int64_t)std::lround(chunks * std::cos(angle));
			to.z += (int64_t)std::lround(chunks * std::sin(angle));
			world->setOrigin(to);
			MoveToCellMiddle(player, world->seed(), to);
			camera.yaw = 6.2831853f * unit(wakeRandom);
			std::cout << "Caught by the Hollow. You wake " << (int)(chunks * chunkSize) << " m away, in chunk (" << to.x << ", " << to.z << ")" << std::endl;
			// A camera path that was playing leads through the maze left behind, so it stops; if it was the benchmark's
			// walk, the benchmark ends here
			if (onPath && benchmark.file != NULL)
			{
				std::cout << "Benchmark: the Hollow caught the camera, so the walk ends here" << std::endl;
				glfwSetWindowShouldClose(window, GL_TRUE);
			}
			onPath = false;
			// The flythrough ends here too, in the black
			if (demo.on)
			{
				std::cout << "Flythrough: the Hollow caught the camera after " << demo.time << " s, so the flight ends here" << std::endl;
				glfwSetWindowShouldClose(window, GL_TRUE);
			}
		}

		// Draw the maze and what lives in it, into the window (or the hidden window's FBO)
		Life life;
		if (monster.present()) life.skinned.push_back(SkinnedInstance{ Renderer::monsterMesh, monster.modelMatrix(), monster.skinning(), Creature });
		plants.update(maze, player.position, simulatedTime, lifeTime);
		for (const Plants::Posed &p : plants.posed())
		{
			if (p.kind == PropKind::Tendril)
			{
				life.skinned.push_back(SkinnedInstance{ tendrilMeshNumber, p.model, p.skinning, Stem });
			}
			else
			{
				life.skinned.push_back(SkinnedInstance{ bloomBodyNumber, p.model, p.skinning, Painted });
				life.skinned.push_back(SkinnedInstance{ bloomEyeNumber, p.model, p.skinning, Glowing });
			}
		}
		moths.update(maze, player.position, lifeTime);
		life.moths = moths.instances();
		if (renderSettings.view == View::Skeleton)
		{
			monster.bones(life.bones);
			life.bones.insert(life.bones.end(), plants.bones().begin(), plants.bones().end());
		}
		life.eaterPosition = director.eaterPosition();
		life.eaterReach = director.eaterReach();
		renderSettings.brightness = director.brightness();
		if (renderSettings.view == View::Map) renderer->renderMap(*world, camera, sceneFBO, width, height);
		else renderer->render(*world, camera, simulatedTime, renderSettings, life, sceneFBO, width, height);

		// The sound of the frame: the panels as the light grid has them (and the lighting pass drew them), the Hollow,
		// the director, and the player's steps
		if (soundscape)
		{
			SoundFrame sound;
			sound.eye = camera.position;
			sound.forward = camera.forward();
			sound.stepPhase = player.bobPhase;
			sound.onFoot = !player.noclip && !onPath && !demo.on;
			sound.running = glm::length(glm::vec2(player.velocity.x, player.velocity.z)) > 2.5f;
			const LightGrid &grid = renderer->lightGrid();
			sound.panels = grid.texels();
			sound.gridSize = LightGrid::size;
			sound.gridCorner = grid.corner();
			sound.hollow = monster.present();
			sound.hollowHead = glm::vec3(monster.position().x, 0.9f * Monster::height, monster.position().y);
			sound.hollowChasing = monster.state() == Monster::State::Chase || monster.state() == Monster::State::Strike;
			sound.hollowFootfalls = monster.footfalls();
			sound.hollowLastFootfall = monster.lastFootfall();
			sound.omen = director.phase() == Director::Phase::Omen;
			sound.omenAt = director.eaterPosition();
			sound.caught = director.phase() == Director::Phase::Caught;
			sound.brightness = director.brightness();
			soundscape->update(sound, deltaTime);
			audio->setMasterVolume(muted ? 0.0f : 1.0f);
			if (soundFile != NULL && !audio->mixToFile(soundFile, deltaTime)) exitCode = 1;
		}

		// F12: the picture as drawn, without the text over it, into the folder the program runs from
		if (screenshotPressed)
		{
			screenshotPressed = false;
			char name[64];
			const std::time_t stamp = std::time(NULL);
			std::strftime(name, sizeof(name), "backrooms-%Y%m%d-%H%M%S.png", std::localtime(&stamp));
			glBindFramebuffer(GL_FRAMEBUFFER, sceneFBO);
			if (SaveScreenshot(name, width, height)) Caption(std::string("Screenshot saved: ") + name);
		}

		// The text over the picture: a caption for 2 s after a key changes something, fading out over its last half
		// second, or in the flythrough its script's caption, larger, in its place; the stats (0) and the help (F1)
		const double captionAge = glfwGetTime() - captionAt;
		if (demo.on)
		{
			float opacity;
			const std::string text = flythrough.caption(demo.time, opacity);
			overlay->add(text, Overlay::Place::BottomMiddle, glm::vec4(1.0f, 0.95f, 0.75f, opacity), 1.5f);
		}
		else if (captionAge < 2.0) overlay->add(caption, Overlay::Place::BottomMiddle, glm::vec4(1.0f, 0.95f, 0.75f, (float)glm::min(1.0, 2.0 * (2.0 - captionAge))));
		if (showStats)
		{
			std::stringstream stats;
			// Lines of at most about 56 letters, so that the stats and the help fit side by side in a 16:9 window
			// The frame rate and the light probes' rates are measured over 2 s, for the title: until then, "measuring"
			stats << std::fixed << std::setprecision(1) << "Frames per second: ";
			if (shownFps > 0.0f) stats << shownFps << " (" << 1000.0f / shownFps << " ms a frame)";
			else stats << "measuring";
			stats << "\nGPU ms:";
			for (int pass = 0; pass < GpuTimers::passCount; ++pass)
			{
				stats << (pass == 4 ? "\n  " : pass > 0 ? ", " : " ") << GpuTimers::Name((GpuTimers::Pass)pass) << " " << renderer->timers().recentMs((GpuTimers::Pass)pass);
			}
			const Specular &rt = renderer->specular();
			if (renderSettings.rayTracing && rt.layerMs() > 0.0f) stats << "\nRay tracing: " << rt.layerMs() << " ms on the CPU at 1/" << rt.scale() << " size,\n  " << rt.rays() / (rt.layerMs() * 1000.0f) << " million rays a second";
			if (renderSettings.gi && shownFps > 0.0f) stats << "\nLight probes: " << std::setprecision(0) << shownProbeUpdates << " updated a second,\n  " << std::setprecision(2) << shownProbeRays / 1e6f << " million rays a second" << std::setprecision(1);
			const ChunkCoord here = world->origin();
			const ChunkLayout *layout = world->layoutAt(here);
			stats << "\nChunk (" << here.x << ", " << here.z << "), " << player.position.x << " m east and " << player.position.z << " m south in it"
			      << (layout != NULL ? std::string(",\n  in the ") + ZoneName(layout->zone) : std::string())
			      << "\n" << world->chunksLoaded() << " chunks loaded, " << world->chunksBuilt() << " built and " << world->chunksFreed() << " freed so far";
			if (monster.present()) stats << "\nThe Hollow: " << Monster::StateName(monster.state()) << ", " << glm::length(monster.position() - glm::vec2(player.position.x, player.position.z)) << " m away";
			else if (director.phase() == Director::Phase::Omen) stats << "\nThe Hollow: coming (the omen)";
			else if (director.phase() == Director::Phase::Quiet) stats << "\nThe Hollow: away, back in " << std::setprecision(0) << director.timeToNext() << " s" << std::setprecision(1);
			if (soundscape) stats << "\nSound: tension " << std::setprecision(2) << soundscape->tension() << ", the mixing thread " << std::setprecision(1) << 100.0f * shownSoundLoad << "% busy" << (muted ? " (muted)" : "");
			overlay->add(stats.str(), Overlay::Place::TopLeft, glm::vec4(0.85f, 1.0f, 0.85f, 1.0f));
		}
		if (showHelp) overlay->add(helpText, Overlay::Place::TopRight);
		if (paused) overlay->add("Time paused (P)", Overlay::Place::TopRight, glm::vec4(1.0f, 0.85f, 0.6f, 1.0f));
		if (onPath && benchmark.file == NULL && soak.minutes <= 0.0f) overlay->add("Camera path (C)", Overlay::Place::TopRight, glm::vec4(1.0f, 0.85f, 0.6f, 1.0f));
		overlay->draw(sceneFBO, width, height);

		// The resize test: any OpenGL error in the frame fails it
		if (resizeTest.on)
		{
			for (GLenum error = glGetError(); error != GL_NO_ERROR; error = glGetError())
			{
				++resizeTest.errors;
				std::cerr << "OpenGL error 0x" << std::hex << error << std::dec << " in frame " << frameNumber << ", at " << width << " x " << height << std::endl;
			}
		}

		// --demo-shots: a picture of every second of the flight, the text over it too, and where the Hollow is then, in
		// metres from the level's corner as the script has places
		if (demo.shotsFolder != NULL && frameNumber % 60 == 0)
		{
			std::stringstream name;
			name << demo.shotsFolder << "/" << std::setw(3) << std::setfill('0') << frameNumber / 60 << ".png";
			if (!SaveScreenshot(name.str().c_str(), width, height)) exitCode = 1;
			if (monster.present())
			{
				const glm::vec3 level = world->offsetOf(ChunkCoord{ 0, 0 });
				std::cout << "Flythrough, " << frameNumber / 60 << " s: the Hollow is " << Monster::StateName(monster.state()) << " at ("
				          << monster.position().x - level.x << ", " << monster.position().y - level.z << ") m" << std::endl;
			}
		}

		// Screenshot: after the last frame, save the picture and quit
		if (screenshotFile && ++framesDrawn == screenshotFrames)
		{
			bool saved = compareWithCpu ? CompareWithCpu(*renderer, screenshotFile, width, height) : SaveScreenshot(screenshotFile, width, height);
			if (!saved) exitCode = 1;
			glfwSetWindowShouldClose(window, GL_TRUE);
		}

		// The flight test times each whole frame, waiting until the GPU has finished drawing it
		if (flight.on)
		{
			glFinish();
			double took = glfwGetTime() - now;
			++flight.frames;
			// The first frame is startup, not flight: it builds the first chunks on the spot, and the driver finishes
			// preparing each pass the first time it is used. So it is reported on its own.
			if (flight.frames == 1)
			{
				flight.firstFrame = took;
				flight.probesFrom = glfwGetTime();
				flight.probeUpdatesFrom = renderer->probes().updates();
				flight.probeRaysFrom = renderer->probes().raysTraced();
			}
			else
			{
				if (took > flight.slowest)
				{
					flight.slowest = took;
					flight.slowestFrame = flight.frames;
				}
				if (took > 0.050) ++flight.slowFrames;
				const Specular &rt = renderer->specular();
				if (renderSettings.rayTracing && rt.layerMs() > 0.0f)
				{
					++flight.tracedFrames;
					flight.tracedMs += rt.layerMs();
					flight.slowestTracedMs = glm::max(flight.slowestTracedMs, (double)rt.layerMs());
					flight.rays += (double)rt.rays();
					++flight.framesAtScale[rt.scale()];
				}
			}
			if (simulatedTime >= flight.stopAt)
			{
				std::cout << "Flight test: " << flight.frames << " frames, " << simulatedTime << " s of flight at 7 m/s, "
				          << flight.bordersCrossed << " chunk borders crossed, " << world->chunksBuilt() << " chunks built, "
				          << world->chunksFreed() << " freed, " << world->chunksLoaded() << " loaded at the end\n"
				          << "First frame (startup): " << flight.firstFrame * 1000.0 << " ms. After it, the slowest frame: "
				          << flight.slowest * 1000.0 << " ms (frame " << flight.slowestFrame << "), and frames over 50 ms: "
				          << flight.slowFrames << "\nGPU time per pass, average and slowest:";
				const GpuTimers &timers = renderer->timers();
				for (int pass = 0; pass < GpuTimers::passCount; ++pass) {
					GpuTimers::Pass p = (GpuTimers::Pass)pass;
					std::cout << "  " << GpuTimers::Name(p) << " " << std::fixed << std::setprecision(2) << timers.averageMs(p) << " / " << timers.slowestMs(p) << " ms";
				}
				std::cout << "\nRay tracing: a specular layer in " << flight.tracedFrames << " frames (at scale 2: "
				          << flight.framesAtScale[2] << ", 3: " << flight.framesAtScale[3] << ", 4: " << flight.framesAtScale[4]
				          << "), on the CPU " << (flight.tracedFrames > 0 ? flight.tracedMs / flight.tracedFrames : 0.0) << " ms on average and "
				          << flight.slowestTracedMs << " ms at most, "
				          << (flight.tracedMs > 0.0 ? flight.rays / flight.tracedMs / 1000.0 : 0.0) << " million rays a second" << std::endl;
				if (audio) std::cout << "Sound: the mixing thread was busy " << 100.0f * audio->load() << "% of the time" << std::endl;
				if (renderSettings.gi)
				{
					const double probeSeconds = glfwGetTime() - flight.probesFrom;
					const double probeUpdates = (renderer->probes().updates() - flight.probeUpdatesFrom) / probeSeconds;
					std::cout << "Light probes: " << probeUpdates << " updates a second, each probe every "
					          << (probeUpdates > 0.0 ? ProbeField::count / probeUpdates : 0.0) << " s, "
					          << (renderer->probes().raysTraced() - flight.probeRaysFrom) / probeSeconds / 1e6 << " million rays a second" << std::endl;
				}
				if (flight.slowFrames > 0) exitCode = 1;
				glfwSetWindowShouldClose(window, GL_TRUE);
			}
		}

		// The benchmark and the soak test time each whole frame too, as the flight test does; the first is startup
		if ((benchmark.file != NULL || soak.minutes > 0.0f) && frameNumber > 0)
		{
			glFinish();
			const double took = glfwGetTime() - now;
			if (took > soak.slowest) soak.slowest = took;
			if (took > 0.050) ++soak.slowFrames;
			if (benchmark.file != NULL)
			{
				benchmark.frameMs.push_back(1000.0 * took);
				benchmark.csv << frameNumber << "," << simulatedTime << "," << 1000.0 * took;
				for (int pass = 0; pass < GpuTimers::passCount; ++pass) benchmark.csv << "," << renderer->timers().lastMs((GpuTimers::Pass)pass);
				benchmark.csv << "," << renderer->specular().layerMs() << "\n";
			}
		}
		++frameNumber;
		if (demo.on) demo.time += deltaTime;

		// Swap buffers
		glfwSwapBuffers(window);
		glfwPollEvents();

		// FPS in the window title, as in Lab 4:
		// count the frames over a few seconds and take the average (in real time, also for a screenshot)
		frames++;
		fTime += frameTime;
		if (fTime > 2.0f) {
			float fps = frames / fTime;
			shownFps = fps;
			if (audio) shownSoundLoad = audio->load();
			// The light probes over the same seconds: how many were updated a second, and the rays they traced
			const ProbeField &probes = renderer->probes();
			const float probeUpdates = (probes.updates() - titleProbeUpdates) / fTime;
			const float probeRays = (probes.raysTraced() - titleProbeRays) / fTime;
			titleProbeUpdates = probes.updates();
			titleProbeRays = probes.raysTraced();
			shownProbeUpdates = probeUpdates;
			shownProbeRays = probeRays;
			frames = 0;
			fTime = 0;
			std::stringstream stream;
			stream << std::fixed << std::setprecision(2) << "Eternal Backrooms | Frames per second (FPS): " << fps << " | GPU ms:";
			for (int pass = 0; pass < GpuTimers::passCount; ++pass) {
				stream << std::setprecision(1) << " " << GpuTimers::Name((GpuTimers::Pass)pass) << " " << renderer->timers().recentMs((GpuTimers::Pass)pass);
			}
			// The ray tracer, in the last frame: how long the specular layer took on the CPU, and how fast it traced
			const Specular &rt = renderer->specular();
			if (renderSettings.rayTracing && rt.layerMs() > 0.0f)
				stream << " | ray tracing " << rt.layerMs() << " ms at 1/" << rt.scale() << " resolution, "
				       << rt.rays() / (rt.layerMs() * 1000.0f) << " million rays/s";
			if (renderSettings.gi)
				stream << " | light probes " << std::setprecision(0) << probeUpdates << " updates/s, "
				       << std::setprecision(1) << probeRays / 1e6f << " million rays/s";
			glfwSetWindowTitle(window, stream.str().c_str());
		}

	} // Check if the ESC key was pressed or the window was closed
	while (!glfwWindowShouldClose(window));

	if (resizeTest.on)
	{
		std::cout << "Resize test: " << frameNumber << " frames, " << resizeTest.errors << " OpenGL errors" << std::endl;
		if (resizeTest.errors > 0) exitCode = 1;
	}

	// The benchmark's summary: the frame rate, the frame times' spread, and the GPU's passes
	if (benchmark.file != NULL && !benchmark.frameMs.empty())
	{
		std::vector<double> sorted = benchmark.frameMs;
		std::sort(sorted.begin(), sorted.end());
		double sum = 0.0;
		for (double ms : sorted) sum += ms;
		auto percentile = [&](double p) { return sorted[std::min(sorted.size() - 1, (size_t)(p * sorted.size()))]; };
		const double mean = sum / sorted.size();
		std::cout << std::fixed << std::setprecision(2) << "Benchmark: " << sorted.size() << " frames, " << 1000.0 / mean
		          << " frames per second on average; frame time mean " << mean << " ms, median " << percentile(0.5)
		          << " ms, 95% within " << percentile(0.95) << " ms, 99% within " << percentile(0.99) << " ms, slowest "
		          << sorted.back() << " ms\nGPU time per pass on average:";
		double gpu = 0.0;
		for (int pass = 0; pass < GpuTimers::passCount; ++pass)
		{
			const float ms = renderer->timers().averageMs((GpuTimers::Pass)pass);
			gpu += ms;
			std::cout << "  " << GpuTimers::Name((GpuTimers::Pass)pass) << " " << ms;
		}
		std::cout << "  (all " << gpu << " ms)\nSaved every frame in " << benchmark.file << std::endl;
	}

	// Clean up: the sound first, and the maze and the renderer while their GPU objects can still be freed
	soundscape.reset();
	audio.reset();
	overlay.reset();
	world.reset();
	renderer.reset();
	glDeleteFramebuffers(1, &sceneFBO);    // deleting 0 does nothing, so this is fine without a screenshot
	glDeleteRenderbuffers(1, &sceneColorBuffer);
	glDeleteRenderbuffers(1, &sceneDepthBuffer);

	// Close OpenGL window and terminate GLFW
	glfwTerminate();

	return exitCode;
}

static void key_callback(GLFWwindow *window, int key, int /*scancode*/, int action, int /*mode*/)
{
	// Tab releases the mouse (to use other windows), or captures it again
	if (key == GLFW_KEY_TAB && action == GLFW_PRESS) SetMouseCaptured(!mouseCaptured);

	if (action != GLFW_PRESS) return;
	const char *onOff[2] = { "off", "on" };
	if (key == GLFW_KEY_1)
	{
		renderSettings.occlusion = (Occlusion)(((int)renderSettings.occlusion + 1) % (int)Occlusion::count);
		const char *names[(int)Occlusion::count] = { "off", "SSAO (screen-space ambient occlusion)", "GTAO (ground-truth ambient occlusion, from horizons)" };
		Caption(std::string("Ambient occlusion: ") + names[(int)renderSettings.occlusion]);
	}
	if (key == GLFW_KEY_2)
	{
		renderSettings.bloom = !renderSettings.bloom;
		Caption(std::string("Bloom: ") + onOff[renderSettings.bloom]);
	}
	if (key == GLFW_KEY_3)
	{
		renderSettings.gi = !renderSettings.gi;
		Caption(renderSettings.gi ? "Light probes on: bounced light, ray traced on the CPU" : "Light probes off: a stand-in for the bounced light");
	}
	if (key == GLFW_KEY_4)
	{
		renderSettings.rayTracing = !renderSettings.rayTracing;
		Caption(std::string("Ray tracing (mirrors, glass, water): ") + onOff[renderSettings.rayTracing]);
	}
	if (key == GLFW_KEY_F)
	{
		renderSettings.flashlight = !renderSettings.flashlight;
		Caption(std::string("Flashlight: ") + onOff[renderSettings.flashlight]);
	}
	if (key == GLFW_KEY_N)
	{
		player.noclip = !player.noclip;
		Caption(player.noclip ? "Noclip: flying through walls" : "Noclip: off, walking");
	}
	if (key == GLFW_KEY_M)
	{
		muted = !muted;
		Caption(std::string("Sound: ") + onOff[!muted]);
	}
	if (key == GLFW_KEY_P)
	{
		paused = !paused;
		Caption(paused ? "Time paused" : "Time runs again");
	}
	if (key == GLFW_KEY_T)
	{
		teleportPressed = true;
		Caption("Teleport: 1,000,000 m east");
	}
	if (key == GLFW_KEY_G)
	{
		newSeedPressed = true;
		Caption("A new maze, from a new seed");
	}
	if (key == GLFW_KEY_H) callHollowPressed = true;
	if (key == GLFW_KEY_C) cameraPathPressed = true;
	if (key == GLFW_KEY_5)
	{
		renderSettings.shadows = !renderSettings.shadows;
		Caption(renderSettings.shadows ? "Shadow maps on" : "Shadow maps off: only walls block the light");
	}
	if (key == GLFW_KEY_6)
	{
		renderSettings.view = (View)(((int)renderSettings.view + 1) % (int)View::count);
		Caption(std::string("View: ") + ViewName(renderSettings.view));
	}
	if (key == GLFW_KEY_9)
	{
		renderSettings.view = renderSettings.view == View::Skeleton ? View::Final : View::Skeleton;
		Caption(renderSettings.view == View::Skeleton ? "Skeletons: the creatures' bones over the picture" : "View: final");
	}
	if (key == GLFW_KEY_0) showStats = !showStats;
	if (key == GLFW_KEY_F1) showHelp = !showHelp;
	if (key == GLFW_KEY_F12) screenshotPressed = true;

	if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
		glfwSetWindowShouldClose(window, GL_TRUE);
}

// A captured mouse is hidden and held in the window, and only its movement is used
static void SetMouseCaptured(bool captured)
{
	mouseCaptured = captured;
	glfwSetInputMode(window, GLFW_CURSOR, captured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
	// Measure from where the cursor is now, so that the view does not jump
	glfwGetCursorPos(window, &lastCursorX, &lastCursorY);
}
