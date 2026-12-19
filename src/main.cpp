#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

#include <render/shader.h>
#include <app/camera.h>
#include <app/player.h>

#include <vector>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <iomanip>
#include <string>
#define _USE_MATH_DEFINES
#include <math.h>

// Eternal Backrooms
//
// For now: a hand-built test room, to try the camera and the collision before the maze exists.
// It grew from the Lab 3 town square: the meshes, the checkerboard textures, the light with its
// shadow map and the shaders work as they did there, but everything is now in metres.
//
// Controls
//   W / S or Up / Down  walk forwards / backwards
//   Left / Right        turn left / right
//   A / D               step sideways
//   Mouse               look around (Tab releases the mouse, or captures it again)
//   Shift               run
//   N                   noclip: fly through walls, floors and ceilings
//   Esc                 quit
//
// Developer options
//   --pose name                          start from a named viewpoint (see poses[] below)
//   --screenshot file.png [--frames n]   draw n frames (1 if not given) in a hidden window,
//                                        save the last one as a PNG file, and quit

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

// The light: one point light just under the ceiling of the main room, warm like a fluorescent panel
static glm::vec3 lightPosition(-0.5f, 2.45f, 0.8f);
static glm::vec3 lightIntensity(18.0f, 16.0f, 11.0f);

// Shadow mapping: a light camera at the light, looking straight down, as in Lab 3.
// Its field of view is wider than Lab 3's 120 degrees, so that the shadow map covers the whole room.
static glm::vec3 lightUp(0.0f, 0.0f, 1.0f);
static int shadowMapWidth = 0;
static int shadowMapHeight = 0;
static float depthFoV = 150.0f;
static float depthNear = 0.1f;
static float depthFar = 15.0f;

// A checkerboard texture made in code: squares x squares tiles in two colours
static GLuint CreateCheckerTexture(glm::vec3 colorA, glm::vec3 colorB, int squares) {
	const int size = 256;
	std::vector<uint8_t> img(size * size * 3);
	for (int y = 0; y < size; ++y) {
		for (int x = 0; x < size; ++x) {
			bool a = ((x * squares / size) + (y * squares / size)) % 2 == 0;
			glm::vec3 c = a ? colorA : colorB;
			for (int k = 0; k < 3; ++k) img[(y * size + x) * 3 + k] = (uint8_t)(c[k] * 255.0f);
		}
	}

	GLuint texture;
	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, size, size, 0, GL_RGB, GL_UNSIGNED_BYTE, img.data());
	glGenerateMipmap(GL_TEXTURE_2D);
	return texture;
}

// A triangle mesh with one texture.
// Its vertices are already in world coordinates, so it needs no model matrix,
// and the shadow pass can use the depth shaders from part A unchanged.
struct Mesh {
	std::vector<glm::vec3> positions;
	std::vector<glm::vec3> normals;
	std::vector<glm::vec2> uvs;
	std::vector<GLuint> indices;
	GLuint texture = 0;

	// OpenGL buffers
	GLuint vertexArrayID;
	GLuint vertexBufferID;
	GLuint normalBufferID;
	GLuint uvBufferID;
	GLuint indexBufferID;

	// Add one vertex and return its index
	GLuint addVertex(glm::vec3 p, glm::vec3 n, glm::vec2 uv) {
		positions.push_back(p);
		normals.push_back(n);
		uvs.push_back(uv);
		return (GLuint)positions.size() - 1;
	}

	// Add a flat quad. The corners go counter-clockwise as seen from the front:
	// bottom-left, bottom-right, top-right, top-left. The normal comes from a cross product.
	// uvMax says how many times the texture repeats across (x) and up (y) the quad.
	// V = 0 is the top of the image (stb_image gives the top row first), so the bottom corners get V = uvMax.y.
	void addQuad(glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3, glm::vec2 uvMax) {
		glm::vec3 n = glm::normalize(glm::cross(p1 - p0, p2 - p0));
		GLuint i0 = addVertex(p0, n, glm::vec2(0.0f, uvMax.y));
		GLuint i1 = addVertex(p1, n, glm::vec2(uvMax.x, uvMax.y));
		GLuint i2 = addVertex(p2, n, glm::vec2(uvMax.x, 0.0f));
		GLuint i3 = addVertex(p3, n, glm::vec2(0.0f, 0.0f));
		indices.insert(indices.end(), { i0, i1, i2, i0, i2, i3 });
	}

	void initialize() {
		// The vertex array object (VAO) remembers which buffer feeds which shader input,
		// so this is set up once here, and render() only has to bind the VAO.
		glGenVertexArrays(1, &vertexArrayID);
		glBindVertexArray(vertexArrayID);

		glGenBuffers(1, &vertexBufferID);
		glBindBuffer(GL_ARRAY_BUFFER, vertexBufferID);
		glBufferData(GL_ARRAY_BUFFER, positions.size() * sizeof(glm::vec3), positions.data(), GL_STATIC_DRAW);
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 0, 0);

		glGenBuffers(1, &normalBufferID);
		glBindBuffer(GL_ARRAY_BUFFER, normalBufferID);
		glBufferData(GL_ARRAY_BUFFER, normals.size() * sizeof(glm::vec3), normals.data(), GL_STATIC_DRAW);
		glEnableVertexAttribArray(1);
		glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, 0, 0);

		glGenBuffers(1, &uvBufferID);
		glBindBuffer(GL_ARRAY_BUFFER, uvBufferID);
		glBufferData(GL_ARRAY_BUFFER, uvs.size() * sizeof(glm::vec2), uvs.data(), GL_STATIC_DRAW);
		glEnableVertexAttribArray(2);
		glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, 0, 0);

		glGenBuffers(1, &indexBufferID);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, indexBufferID);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, indices.size() * sizeof(GLuint), indices.data(), GL_STATIC_DRAW);

		glBindVertexArray(0);
	}

	// Draw with whatever shader program is active. The caller sets the uniforms.
	void render() {
		glActiveTexture(GL_TEXTURE1);
		glBindTexture(GL_TEXTURE_2D, texture);

		glBindVertexArray(vertexArrayID);
		glDrawElements(GL_TRIANGLES, (GLsizei)indices.size(), GL_UNSIGNED_INT, (void*)0);
		glBindVertexArray(0);
	}

	void cleanup() {
		glDeleteBuffers(1, &vertexBufferID);
		glDeleteBuffers(1, &normalBufferID);
		glDeleteBuffers(1, &uvBufferID);
		glDeleteBuffers(1, &indexBufferID);
		glDeleteVertexArrays(1, &vertexArrayID);
	}
};

// The test room: 10 m x 8 m inside and 2.7 m high, the height of the maze's ceiling.
// A 12 cm wall with a 1 m doorway splits it into a main room and a side room,
// and a square pillar stands in the main room.
// One list of wall rectangles both draws the walls and, from the next step on, stops the player.
static const float ceilingHeight = 2.7f;

static std::vector<Rect> TestRoomWalls() {
	return {
		{ { -5.2f, -4.2f }, { -5.0f,  4.2f } },    // outer walls, 20 cm thick: west
		{ {  5.0f, -4.2f }, {  5.2f,  4.2f } },    // east
		{ { -5.0f, -4.2f }, {  5.0f, -4.0f } },    // north
		{ { -5.0f,  4.0f }, {  5.0f,  4.2f } },    // south
		{ { 1.44f, -4.0f }, { 1.56f,  1.5f } },    // the thin inner wall, with a doorway from z = 1.5 to 2.5
		{ { 1.44f,  2.5f }, { 1.56f,  4.0f } },
		{ { -2.3f, -1.3f }, { -1.7f, -0.7f } },    // a 0.6 m square pillar
	};
}

// Named viewpoints in the test room, so that a screenshot can be taken again from exactly the same place.
// The program starts from "start" unless --pose names another.
struct Pose {
	const char *name;
	float x, z;                  // where the player stands, in metres
	float yawDegrees, pitchDegrees;
};
static const Pose poses[] = {
	{ "start",     -4.2f,  3.2f,   45.0f,  0.0f },    // a corner of the main room, looking at the pillar and the doorway
	{ "doorway",   -1.0f,  2.0f,   90.0f, -5.0f },    // facing the doorway into the side room
	{ "side-room",  4.2f, -3.2f, -152.6f,  0.0f },    // in the dark side room, looking back at the doorway
};

static const Pose *FindPose(const std::string &name) {
	for (const Pose &pose : poses) {
		if (name == pose.name) return &pose;
	}
	return NULL;
}

// A wall or pillar: a box standing on the rectangle r, as high as the ceiling.
// The four sides face outwards, and so does the top (seen only from above the ceiling).
// The texture repeats every `tile` metres, so all walls share one scale whatever their size.
static Mesh MakeBlock(const Rect &r, float height, float tile, GLuint texture) {
	Mesh m;
	m.texture = texture;
	float x0 = r.min.x, x1 = r.max.x, z0 = r.min.y, z1 = r.max.y;
	glm::vec2 uvAlongX((x1 - x0) / tile, height / tile);
	glm::vec2 uvAlongZ((z1 - z0) / tile, height / tile);
	m.addQuad(glm::vec3(x0, 0, z1), glm::vec3(x1, 0, z1), glm::vec3(x1, height, z1), glm::vec3(x0, height, z1), uvAlongX);   // front (+z)
	m.addQuad(glm::vec3(x1, 0, z1), glm::vec3(x1, 0, z0), glm::vec3(x1, height, z0), glm::vec3(x1, height, z1), uvAlongZ);   // right (+x)
	m.addQuad(glm::vec3(x1, 0, z0), glm::vec3(x0, 0, z0), glm::vec3(x0, height, z0), glm::vec3(x1, height, z0), uvAlongX);   // back (-z)
	m.addQuad(glm::vec3(x0, 0, z0), glm::vec3(x0, 0, z1), glm::vec3(x0, height, z1), glm::vec3(x0, height, z0), uvAlongZ);   // left (-x)
	m.addQuad(glm::vec3(x0, height, z1), glm::vec3(x1, height, z1), glm::vec3(x1, height, z0), glm::vec3(x0, height, z0),
		glm::vec2((x1 - x0) / tile, (z1 - z0) / tile));                                                                     // top
	return m;
}

// A floor (facing up) or a ceiling (facing down) over the rectangle r, at height y
static Mesh MakeFloorOrCeiling(const Rect &r, float y, bool facingUp, float tile, GLuint texture) {
	Mesh m;
	m.texture = texture;
	glm::vec2 uv((r.max.x - r.min.x) / tile, (r.max.y - r.min.y) / tile);
	glm::vec3 a(r.min.x, y, r.max.y), b(r.max.x, y, r.max.y), c(r.max.x, y, r.min.y), d(r.min.x, y, r.min.y);
	if (facingUp) m.addQuad(a, b, c, d, uv);
	else m.addQuad(d, c, b, a, uv);    // the other way round, so the normal points down
	return m;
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

int main(int argc, char **argv)
{
	// Developer options: --pose name, --screenshot file.png [--frames n] (see the top of this file)
	const Pose *pose = &poses[0];
	const char *screenshotFile = NULL;
	int screenshotFrames = 1;
	for (int i = 1; i < argc; ++i)
	{
		std::string arg = argv[i];
		if (arg == "--pose" && i + 1 < argc)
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
		else if (arg == "--screenshot" && i + 1 < argc) screenshotFile = argv[++i];
		else if (arg == "--frames" && i + 1 < argc && std::atoi(argv[i + 1]) > 0) screenshotFrames = std::atoi(argv[++i]);
		else
		{
			std::cerr << "Usage: backrooms [--pose name] [--screenshot file.png [--frames n]]" << std::endl;
			return 1;
		}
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

	// A screenshot is drawn in a hidden window, so nothing appears on the screen
	if (screenshotFile) glfwWindowHint(GLFW_VISIBLE, GL_FALSE);

	// Open a window and create its OpenGL context
	window = glfwCreateWindow(windowWidth, windowHeight, "Eternal Backrooms", NULL, NULL);
	if (window == NULL)
	{
		std::cerr << "Failed to open a GLFW window." << std::endl;
		glfwTerminate();
		return -1;
	}
	glfwMakeContextCurrent(window);

	// Ensure we can capture the escape key being pressed below
	glfwSetInputMode(window, GLFW_STICKY_KEYS, GL_TRUE);
	glfwSetKeyCallback(window, key_callback);

	// Capture the mouse for looking around, except for a screenshot, which takes no input
	if (!screenshotFile)
	{
		SetMouseCaptured(true);
		std::cout << "Controls: W/S or Up/Down walk, Left/Right turn, A/D step sideways, mouse look, Shift run,\n"
		             "          N noclip, Tab release or capture the mouse, Esc quit" << std::endl;
	}

	// Load OpenGL functions, gladLoadGL returns the loaded version, 0 on error.
	int version = gladLoadGL(glfwGetProcAddress);
	if (version == 0)
	{
		std::cerr << "Failed to initialize OpenGL context." << std::endl;
		return -1;
	}

	// Shadow map size: the size of the window's frame buffer when it opens, as in part A.
	// It stays the same when the window is resized.
	glfwGetFramebufferSize(window, &shadowMapWidth, &shadowMapHeight);

	// Background: night sky
	glClearColor(0.02f, 0.02f, 0.05f, 0.0f);

	glEnable(GL_DEPTH_TEST);
	glEnable(GL_CULL_FACE);

	// Shaders: the scene shader (texture, lighting, shadow) and the depth shader from part A
	GLuint programID = LoadShadersFromFile(PROJECT_DIR "/shaders/myscene.vert", PROJECT_DIR "/shaders/myscene.frag");
	GLuint depthProgramID = LoadShadersFromFile(PROJECT_DIR "/shaders/depth.vert", PROJECT_DIR "/shaders/depth.frag");
	if (programID == 0 || depthProgramID == 0)
	{
		std::cerr << "Failed to load shaders." << std::endl;
	}
	GLuint mvpMatrixID = glGetUniformLocation(programID, "MVP");
	GLuint lightPositionID = glGetUniformLocation(programID, "lightPosition");
	GLuint lightIntensityID = glGetUniformLocation(programID, "lightIntensity");
	GLuint lightSpaceMatrixID = glGetUniformLocation(programID, "lightSpaceMatrix");
	GLuint shadowMapID = glGetUniformLocation(programID, "shadowMap");
	GLuint textureSamplerID = glGetUniformLocation(programID, "textureSampler");
	GLuint depthMatrixID = glGetUniformLocation(depthProgramID, "lightSpaceMatrix");

	// Textures: checkerboards made in code, so that distances and motion are easy to judge:
	// carpet in 1 m squares, wallpaper in 0.5 m squares, ceiling tiles of 0.6 m
	GLuint carpet = CreateCheckerTexture(glm::vec3(0.50f, 0.42f, 0.26f), glm::vec3(0.44f, 0.37f, 0.23f), 2);
	GLuint wallpaper = CreateCheckerTexture(glm::vec3(0.80f, 0.74f, 0.48f), glm::vec3(0.74f, 0.68f, 0.44f), 2);
	GLuint ceilingTiles = CreateCheckerTexture(glm::vec3(0.84f, 0.82f, 0.74f), glm::vec3(0.76f, 0.74f, 0.66f), 2);

	// The scene: floor, ceiling and the walls of the test room
	std::vector<Rect> walls = TestRoomWalls();
	Rect roomArea = { { -5.2f, -4.2f }, { 5.2f, 4.2f } };
	std::vector<Mesh> meshes;
	meshes.push_back(MakeFloorOrCeiling(roomArea, 0.0f, true, 2.0f, carpet));
	meshes.push_back(MakeFloorOrCeiling(roomArea, ceilingHeight, false, 1.2f, ceilingTiles));
	for (const Rect &wall : walls) meshes.push_back(MakeBlock(wall, ceilingHeight, 1.0f, wallpaper));
	for (Mesh &m : meshes) m.initialize();

	// Start from the chosen viewpoint
	player.position = glm::vec3(pose->x, eyeHeight, pose->z);
	camera.yaw = glm::radians(pose->yawDegrees);
	camera.pitch = glm::radians(pose->pitchDegrees);

	// Shadow map: a depth texture attached to a frame buffer object (FBO), as in part A
	GLuint depthTexture;
	glGenTextures(1, &depthTexture);
	glBindTexture(GL_TEXTURE_2D, depthTexture);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24, shadowMapWidth, shadowMapHeight, 0, GL_DEPTH_COMPONENT, GL_FLOAT, NULL);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

	GLuint depthFBO;
	glGenFramebuffers(1, &depthFBO);
	glBindFramebuffer(GL_FRAMEBUFFER, depthFBO);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, depthTexture, 0);
	glDrawBuffer(GL_NONE);
	glReadBuffer(GL_NONE);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
	{
		std::cerr << "Shadow map FBO is not complete." << std::endl;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, 0);

	// Where pass 2 draws: normally the window (frame buffer 0).
	// A screenshot draws into an FBO of the same size instead: OpenGL does not promise to keep
	// the pixels of a window that is not on the screen, but an FBO's pixels can always be read back.
	GLuint sceneFBO = 0, sceneColorBuffer = 0, sceneDepthBuffer = 0;
	if (screenshotFile)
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

	int framesDrawn = 0;
	int exitCode = 0;
	float fTime = 0.0f;			// Time for measuring fps
	unsigned long frames = 0;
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

		double now = glfwGetTime();
		float frameTime = (float)(now - lastTime);     // real time since the last frame
		lastTime = now;

		// Time step for moving and turning. A screenshot steps a fixed 1/60 s per frame, so the same command
		// always gives the same picture; otherwise it is the real frame time, at most 0.1 s, so a stall is no jump.
		float deltaTime = screenshotFile ? 1.0f / 60.0f : glm::min(frameTime, 0.1f);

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

		// Walk the way the camera faces, sliding along the walls; the player then puts the camera at its eye
		PlayerInput input;
		input.forward = (KeyDown(GLFW_KEY_W) || KeyDown(GLFW_KEY_UP) ? 1.0f : 0.0f)
			- (KeyDown(GLFW_KEY_S) || KeyDown(GLFW_KEY_DOWN) ? 1.0f : 0.0f);
		input.strafe = (KeyDown(GLFW_KEY_D) ? 1.0f : 0.0f) - (KeyDown(GLFW_KEY_A) ? 1.0f : 0.0f);
		input.run = KeyDown(GLFW_KEY_LEFT_SHIFT) || KeyDown(GLFW_KEY_RIGHT_SHIFT);
		player.update(input, camera, deltaTime, walls);

		// Light-space view and projection: a camera at the light, looking straight down
		glm::mat4 lightView = glm::lookAt(lightPosition, lightPosition + glm::vec3(0.0f, -1.0f, 0.0f), lightUp);
		glm::mat4 lightProjection = glm::perspective(glm::radians(depthFoV), (float)shadowMapWidth / shadowMapHeight, depthNear, depthFar);
		glm::mat4 lightSpaceMatrix = lightProjection * lightView;

		// Pass 1: depth from the light into the shadow map, with the acne fix from Lab 3
		glBindFramebuffer(GL_FRAMEBUFFER, depthFBO);
		glViewport(0, 0, shadowMapWidth, shadowMapHeight);
		glClear(GL_DEPTH_BUFFER_BIT);
		glUseProgram(depthProgramID);
		glUniformMatrix4fv(depthMatrixID, 1, GL_FALSE, &lightSpaceMatrix[0][0]);
		glEnable(GL_POLYGON_OFFSET_FILL);
		glPolygonOffset(2.0f, 4.0f);
		for (Mesh &m : meshes) m.render();
		glDisable(GL_POLYGON_OFFSET_FILL);

		// Pass 2: the scene from the camera, into the window (or the screenshot's FBO)
		glBindFramebuffer(GL_FRAMEBUFFER, sceneFBO);
		glViewport(0, 0, width, height);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		glm::mat4 vp = camera.projectionMatrix((float)width / height) * camera.viewMatrix();

		glUseProgram(programID);
		glUniformMatrix4fv(mvpMatrixID, 1, GL_FALSE, &vp[0][0]);
		glUniform3fv(lightPositionID, 1, &lightPosition[0]);
		glUniform3fv(lightIntensityID, 1, &lightIntensity[0]);
		glUniformMatrix4fv(lightSpaceMatrixID, 1, GL_FALSE, &lightSpaceMatrix[0][0]);

		// Two textures at once, so two texture units:
		// unit 0 = the shadow map, unit 1 = the texture of each mesh (bound in Mesh::render)
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, depthTexture);
		glUniform1i(shadowMapID, 0);
		glUniform1i(textureSamplerID, 1);

		for (Mesh &m : meshes) m.render();

		// Screenshot: after the last frame, save the picture and quit
		if (screenshotFile && ++framesDrawn == screenshotFrames)
		{
			if (!SaveScreenshot(screenshotFile, width, height)) exitCode = 1;
			glfwSetWindowShouldClose(window, GL_TRUE);
		}

		// Swap buffers
		glfwSwapBuffers(window);
		glfwPollEvents();

		// FPS in the window title, as in Lab 4:
		// count the frames over a few seconds and take the average (in real time, also for a screenshot)
		frames++;
		fTime += frameTime;
		if (fTime > 2.0f) {
			float fps = frames / fTime;
			frames = 0;
			fTime = 0;
			std::stringstream stream;
			stream << std::fixed << std::setprecision(2) << "Eternal Backrooms | Frames per second (FPS): " << fps;
			glfwSetWindowTitle(window, stream.str().c_str());
		}

	} // Check if the ESC key was pressed or the window was closed
	while (!glfwWindowShouldClose(window));

	// Clean up
	for (Mesh &m : meshes) m.cleanup();
	GLuint textures[] = { carpet, wallpaper, ceilingTiles, depthTexture };
	glDeleteTextures(4, textures);
	glDeleteFramebuffers(1, &depthFBO);
	glDeleteFramebuffers(1, &sceneFBO);    // deleting 0 does nothing, so this is fine without a screenshot
	glDeleteRenderbuffers(1, &sceneColorBuffer);
	glDeleteRenderbuffers(1, &sceneDepthBuffer);
	glDeleteProgram(programID);
	glDeleteProgram(depthProgramID);

	// Close OpenGL window and terminate GLFW
	glfwTerminate();

	return exitCode;
}

static void key_callback(GLFWwindow *window, int key, int /*scancode*/, int action, int /*mode*/)
{
	// Tab releases the mouse (to use other windows), or captures it again
	if (key == GLFW_KEY_TAB && action == GLFW_PRESS) SetMouseCaptured(!mouseCaptured);

	if (key == GLFW_KEY_N && action == GLFW_PRESS) player.noclip = !player.noclip;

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
