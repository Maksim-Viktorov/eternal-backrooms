#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

#include <render/shader.h>

#include <vector>
#include <cstdlib>
#include <iostream>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <string>
#define _USE_MATH_DEFINES
#include <math.h>

// Eternal Backrooms
//
// The project starts from the Lab 3 scene below, to check that the lab code builds and runs here.
//
// Lab 3, part B: a small town square at night, lit by one lamp, with shadows.
//
// Most of the geometry is made in code: textured box buildings, a round tower (a cylinder)
// and a ball (a sphere) on a plinth. One 3D model, Spot the cow, is loaded from an OBJ file.
// The lighting and the shadow mapping work the same way as in lab3_cornellbox.cpp.
//
// Controls
//   Arrow keys  orbit the camera (left / right, up / down)
//   W / S       zoom in / out
//   Space       stop / start the lamp moving around the square
//   R           reset the camera and the lamp
//   Esc         quit
//
// Developer option
//   --screenshot file.png [--frames n]   draw n frames (1 if not given) in a hidden window,
//                                        save the last one as a PNG file, and quit

static GLFWwindow *window;
static int windowWidth = 1280;
static int windowHeight = 720;

static void key_callback(GLFWwindow *window, int key, int scancode, int action, int mode);

// Camera: it sits on a sphere around lookat, like in Lab 2
static glm::vec3 lookat(0.0f, 60.0f, 0.0f);
static glm::vec3 up(0.0f, 1.0f, 0.0f);
static float viewAzimuth = 1.2f;        // angle around the vertical axis, in radians
static float viewPolar = 0.45f;         // angle above the ground, in radians
static float viewDistance = 950.0f;
static float FoV = 45.0f;
static float zNear = 10.0f;
static float zFar = 3000.0f;

// Lamp: a point light that circles above the square
static glm::vec3 lightIntensity(6.0e5f, 4.5e5f, 3.0e5f);   // warm white: more red than blue
static float lampHeight = 350.0f;
static float lampRadius = 150.0f;
static float lampAngle = 0.5f;
static bool lampMoving = true;

// Shadow mapping: a light camera at the lamp, looking straight down, as in part A
static glm::vec3 lightUp(0.0f, 0.0f, 1.0f);
static int shadowMapWidth = 0;
static int shadowMapHeight = 0;
static float depthFoV = 120.0f;
static float depthNear = 50.0f;
static float depthFar = 1000.0f;

// Same loader as in Lab 2: an image file -> an OpenGL texture that repeats (GL_REPEAT)
static GLuint LoadTextureTileBox(const char *texture_file_path) {
	int w, h, channels;
	uint8_t* img = stbi_load(texture_file_path, &w, &h, &channels, 3);
	GLuint texture;
	glGenTextures(1, &texture);
	glBindTexture(GL_TEXTURE_2D, texture);

	// To tile textures on a box, we set wrapping to repeat
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);

	if (img) {
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, img);
		glGenerateMipmap(GL_TEXTURE_2D);
	} else {
		std::cout << "Failed to load texture " << texture_file_path << std::endl;
	}
	stbi_image_free(img);

	return texture;
}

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

// The ground: one big square at y = 0, facing up, with the texture repeated
static Mesh MakeGround(float size, float repeats, GLuint texture) {
	Mesh m;
	m.texture = texture;
	float h = size / 2.0f;
	m.addQuad(glm::vec3(-h, 0, h), glm::vec3(h, 0, h), glm::vec3(h, 0, -h), glm::vec3(-h, 0, -h), glm::vec2(repeats, repeats));
	return m;
}

// A box standing on the ground: 4 textured sides and a roof, turned by angle (radians) around the vertical axis.
// No bottom face, because nobody can see it.
static Mesh MakeBox(glm::vec3 base, glm::vec3 size, float angle, GLuint texture) {
	Mesh m;
	m.texture = texture;

	// Corner positions: turn around Y, then move to base
	float hx = size.x / 2.0f, hz = size.z / 2.0f, h = size.y;
	glm::mat4 toWorld = glm::rotate(glm::translate(glm::mat4(1.0f), base), angle, glm::vec3(0, 1, 0));
	auto corner = [&](float x, float y, float z) { return glm::vec3(toWorld * glm::vec4(x, y, z, 1.0f)); };

	// One copy of the image across each side, repeated upwards so that the windows keep their shape
	glm::vec2 uvFront(1.0f, h / size.x);
	glm::vec2 uvSide(1.0f, h / size.z);

	m.addQuad(corner(-hx, 0,  hz), corner( hx, 0,  hz), corner( hx, h,  hz), corner(-hx, h,  hz), uvFront);   // front (+Z)
	m.addQuad(corner( hx, 0,  hz), corner( hx, 0, -hz), corner( hx, h, -hz), corner( hx, h,  hz), uvSide);    // right (+X)
	m.addQuad(corner( hx, 0, -hz), corner(-hx, 0, -hz), corner(-hx, h, -hz), corner( hx, h, -hz), uvFront);   // back (-Z)
	m.addQuad(corner(-hx, 0, -hz), corner(-hx, 0,  hz), corner(-hx, h,  hz), corner(-hx, h, -hz), uvSide);    // left (-X)
	m.addQuad(corner(-hx, h,  hz), corner( hx, h,  hz), corner( hx, h, -hz), corner(-hx, h, -hz), glm::vec2(0.0f));   // roof: one texel, so one flat colour
	return m;
}

// A round tower: a cylinder standing on the ground, with a flat roof.
// The side has one normal per vertex, pointing straight out from the axis, so the lighting is smooth.
static Mesh MakeCylinder(glm::vec3 base, float radius, float height, int segments, float uRepeat, GLuint texture) {
	Mesh m;
	m.texture = texture;

	// The texture repeats uRepeat times around, and upwards as often as keeps its shape
	float vMax = height / (2.0f * (float)M_PI * radius / uRepeat);

	// Side: a ring of vertices at the bottom and one at the top.
	// The angle goes clockwise seen from above (z = -sin), so each quad is counter-clockwise seen from outside.
	// The first and last columns are at the same place but get different u (0 and uRepeat),
	// so the texture wraps around without a jump.
	GLuint first = (GLuint)m.positions.size();
	for (int i = 0; i <= segments; ++i) {
		float theta = 2.0f * (float)M_PI * i / segments;
		glm::vec3 n(cos(theta), 0.0f, -sin(theta));
		float u = uRepeat * i / segments;
		m.addVertex(base + radius * n, n, glm::vec2(u, vMax));                                // bottom
		m.addVertex(base + radius * n + glm::vec3(0, height, 0), n, glm::vec2(u, 0.0f));      // top
	}
	for (int i = 0; i < segments; ++i) {
		GLuint b0 = first + 2 * i, t0 = b0 + 1, b1 = b0 + 2, t1 = b0 + 3;
		m.indices.insert(m.indices.end(), { b0, b1, t1, b0, t1, t0 });
	}

	// Roof: a fan of triangles around the centre, facing up, in one flat colour
	glm::vec3 roofNormal(0, 1, 0);
	GLuint centre = m.addVertex(base + glm::vec3(0, height, 0), roofNormal, glm::vec2(0.0f));
	GLuint ring = (GLuint)m.positions.size();
	for (int i = 0; i <= segments; ++i) {
		float theta = 2.0f * (float)M_PI * i / segments;
		m.addVertex(base + glm::vec3(radius * cos(theta), height, -radius * sin(theta)), roofNormal, glm::vec2(0.0f));
	}
	for (int i = 0; i < segments; ++i) {
		m.indices.insert(m.indices.end(), { centre, ring + i, ring + i + 1 });
	}
	return m;
}

// A sphere made of rings (latitude) and segments (longitude).
// On a sphere, the normal at a point is simply the direction from the centre to that point.
static Mesh MakeSphere(glm::vec3 centre, float radius, int rings, int segments, GLuint texture) {
	Mesh m;
	m.texture = texture;
	for (int j = 0; j <= rings; ++j) {
		float phi = (float)M_PI * j / rings;                    // 0 at the top, pi at the bottom
		for (int i = 0; i <= segments; ++i) {
			float theta = 2.0f * (float)M_PI * i / segments;    // around, clockwise seen from above, as for the cylinder
			glm::vec3 n(sin(phi) * cos(theta), cos(phi), -sin(phi) * sin(theta));
			m.addVertex(centre + radius * n, n, glm::vec2((float)i / segments, (float)j / rings));
		}
	}
	// Row j + 1 is below row j, so each quad is: bottom-left, bottom-right, top-right, top-left
	for (int j = 0; j < rings; ++j) {
		for (int i = 0; i < segments; ++i) {
			GLuint top0 = j * (segments + 1) + i, top1 = top0 + 1;
			GLuint bottom0 = top0 + (segments + 1), bottom1 = bottom0 + 1;
			m.indices.insert(m.indices.end(), { bottom0, bottom1, top1, bottom0, top1, top0 });
		}
	}
	return m;
}

// A 3D model from an OBJ file, with one texture.
// It is scaled to the given height, turned by angle (radians) around the vertical axis,
// and moved so that it stands on the ground at base. Like the shapes above, its vertices
// end up in world coordinates, so the shadow pass can draw it unchanged.
static Mesh LoadOBJ(const char *path, glm::vec3 base, float height, float angle, GLuint texture) {
	Mesh m;
	m.texture = texture;

	// Read the positions (v), texture coordinates (vt) and faces (f).
	// A face corner is written "p/t", "p", "p//n" or "p/t/n": indices into the v and vt lists, counted from 1.
	// Only p and t are kept: the normals are computed below.
	std::vector<glm::vec3> filePositions;
	std::vector<glm::vec2> fileUVs;
	std::vector<glm::ivec2> corners;    // (p, t) of each triangle corner, 3 per triangle; 0 means "not given"
	std::ifstream file(path);
	std::string line;
	while (std::getline(file, line)) {
		std::istringstream in(line);
		std::string type;
		in >> type;
		if (type == "v") {
			glm::vec3 p;
			in >> p.x >> p.y >> p.z;
			filePositions.push_back(p);
		} else if (type == "vt") {
			glm::vec2 t;
			in >> t.x >> t.y;
			fileUVs.push_back(t);
		} else if (type == "f") {
			std::vector<glm::ivec2> face;
			std::string corner, part;
			while (in >> corner) {
				glm::ivec2 c(0);
				std::istringstream parts(corner);
				for (int k = 0; k < 2 && std::getline(parts, part, '/'); ++k)
					if (!part.empty()) c[k] = std::stoi(part);
				face.push_back(c);
			}
			// A face with more than 3 corners becomes a fan of triangles around its first corner
			for (size_t i = 1; i + 1 < face.size(); ++i)
				corners.insert(corners.end(), { face[0], face[i], face[i + 1] });
		}
	}
	if (filePositions.empty()) {
		std::cout << "Failed to load model " << path << std::endl;
		return m;
	}

	// File coordinates -> world coordinates, read from right to left: put the lowest point at y = 0
	// and the middle on the vertical axis, scale to the wanted height, turn, and move to base
	glm::vec3 lo = filePositions[0], hi = filePositions[0];
	for (const glm::vec3 &p : filePositions) {
		lo = glm::min(lo, p);
		hi = glm::max(hi, p);
	}
	glm::mat4 toWorld = glm::translate(glm::mat4(1.0f), base)
		* glm::rotate(glm::mat4(1.0f), angle, glm::vec3(0, 1, 0))
		* glm::scale(glm::mat4(1.0f), glm::vec3(height / (hi.y - lo.y)))
		* glm::translate(glm::mat4(1.0f), -glm::vec3((lo.x + hi.x) / 2.0f, lo.y, (lo.z + hi.z) / 2.0f));
	std::vector<glm::vec3> positions;
	for (const glm::vec3 &p : filePositions) positions.push_back(glm::vec3(toWorld * glm::vec4(p, 1.0f)));

	// Smooth normals, one per position: the sum of the normals of the triangles around it, then normalised.
	// The corners of each triangle go counter-clockwise as seen from outside, so the cross product points out.
	// It is longer for bigger triangles, so they count more.
	std::vector<glm::vec3> normals(positions.size(), glm::vec3(0.0f));
	for (size_t i = 0; i < corners.size(); i += 3) {
		glm::vec3 a = positions[corners[i].x - 1], b = positions[corners[i + 1].x - 1], c = positions[corners[i + 2].x - 1];
		glm::vec3 n = glm::cross(b - a, c - a);
		for (int k = 0; k < 3; ++k) normals[corners[i + k].x - 1] += n;
	}

	// One vertex per triangle corner. OBJ puts v = 0 at the bottom of the image,
	// but stb_image gives the top row first (see addQuad), so v is flipped.
	for (const glm::ivec2 &c : corners) {
		glm::vec2 uv = c.y > 0 ? glm::vec2(fileUVs[c.y - 1].x, 1.0f - fileUVs[c.y - 1].y) : glm::vec2(0.0f);
		m.indices.push_back(m.addVertex(positions[c.x - 1], glm::normalize(normals[c.x - 1]), uv));
	}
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
	// Developer option: --screenshot file.png [--frames n] (see the top of this file)
	const char *screenshotFile = NULL;
	int screenshotFrames = 1;
	for (int i = 1; i < argc; ++i)
	{
		std::string arg = argv[i];
		if (arg == "--screenshot" && i + 1 < argc) screenshotFile = argv[++i];
		else if (arg == "--frames" && i + 1 < argc && std::atoi(argv[i + 1]) > 0) screenshotFrames = std::atoi(argv[++i]);
		else
		{
			std::cerr << "Usage: backrooms [--screenshot file.png [--frames n]]" << std::endl;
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

	// Textures: four facades from Lab 2, two checkerboards made in code, and the texture of the Spot model
	GLuint facade0 = LoadTextureTileBox(PROJECT_DIR "/assets/lab3/facade0.jpg");
	GLuint facade1 = LoadTextureTileBox(PROJECT_DIR "/assets/lab3/facade1.jpg");
	GLuint facade3 = LoadTextureTileBox(PROJECT_DIR "/assets/lab3/facade3.jpg");
	GLuint facade4 = LoadTextureTileBox(PROJECT_DIR "/assets/lab3/facade4.jpg");
	GLuint paving = CreateCheckerTexture(glm::vec3(0.60f, 0.58f, 0.55f), glm::vec3(0.45f, 0.44f, 0.42f), 2);
	GLuint ballTexture = CreateCheckerTexture(glm::vec3(0.85f, 0.15f, 0.10f), glm::vec3(0.90f, 0.88f, 0.80f), 8);
	GLuint cowTexture = LoadTextureTileBox(PROJECT_DIR "/assets/lab3/spot_texture.png");

	// The scene
	std::vector<Mesh> meshes;
	meshes.push_back(MakeGround(800.0f, 16.0f, paving));
	meshes.push_back(MakeBox(glm::vec3(-250, 0, -230), glm::vec3(150, 200, 120), 0.0f, facade0));
	meshes.push_back(MakeBox(glm::vec3(240, 0, -240), glm::vec3(170, 150, 130), 0.0f, facade1));
	meshes.push_back(MakeBox(glm::vec3(-260, 0, 220), glm::vec3(130, 130, 150), 0.3f, facade3));
	meshes.push_back(MakeCylinder(glm::vec3(230, 0, 210), 60.0f, 260.0f, 48, 3.0f, facade4));
	meshes.push_back(MakeBox(glm::vec3(0, 0, 0), glm::vec3(70, 40, 70), 0.0f, paving));      // plinth
	meshes.push_back(MakeSphere(glm::vec3(0, 85, 0), 45.0f, 24, 48, ballTexture));            // ball on the plinth
	meshes.push_back(LoadOBJ(PROJECT_DIR "/assets/lab3/spot_triangulated.obj", glm::vec3(-110, 0, 150), 90.0f, -1.7f, cowTexture));   // Spot the cow, 90 high
	for (Mesh &m : meshes) m.initialize();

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

		// Move the lamp around the square: 0.5 radians per second.
		// A screenshot steps a fixed 1/60 s per frame instead, so the same command always gives the same picture.
		float deltaTime = screenshotFile ? 1.0f / 60.0f : frameTime;
		if (lampMoving) lampAngle += 0.5f * deltaTime;
		glm::vec3 lightPosition(lampRadius * cos(lampAngle), lampHeight, lampRadius * sin(lampAngle));

		// Light-space view and projection: a camera at the lamp, looking straight down
		glm::mat4 lightView = glm::lookAt(lightPosition, lightPosition + glm::vec3(0.0f, -1.0f, 0.0f), lightUp);
		glm::mat4 lightProjection = glm::perspective(glm::radians(depthFoV), (float)shadowMapWidth / shadowMapHeight, depthNear, depthFar);
		glm::mat4 lightSpaceMatrix = lightProjection * lightView;

		// Pass 1: depth from the lamp into the shadow map, with the acne fix from part A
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

		glm::vec3 eye = lookat + viewDistance * glm::vec3(cos(viewPolar) * cos(viewAzimuth), sin(viewPolar), cos(viewPolar) * sin(viewAzimuth));
		glm::mat4 viewMatrix = glm::lookAt(eye, lookat, up);
		glm::mat4 projectionMatrix = glm::perspective(glm::radians(FoV), (float)width / height, zNear, zFar);
		glm::mat4 vp = projectionMatrix * viewMatrix;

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
	GLuint textures[] = { facade0, facade1, facade3, facade4, paving, ballTexture, cowTexture, depthTexture };
	glDeleteTextures(8, textures);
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
	bool pressed = (action == GLFW_PRESS || action == GLFW_REPEAT);

	if (key == GLFW_KEY_LEFT && pressed) viewAzimuth -= 0.05f;
	if (key == GLFW_KEY_RIGHT && pressed) viewAzimuth += 0.05f;
	if (key == GLFW_KEY_UP && pressed) viewPolar = glm::min(viewPolar + 0.05f, 1.5f);
	if (key == GLFW_KEY_DOWN && pressed) viewPolar = glm::max(viewPolar - 0.05f, 0.05f);
	if (key == GLFW_KEY_W && pressed) viewDistance = glm::max(viewDistance - 25.0f, 200.0f);
	if (key == GLFW_KEY_S && pressed) viewDistance = glm::min(viewDistance + 25.0f, 2000.0f);

	if (key == GLFW_KEY_SPACE && action == GLFW_PRESS) lampMoving = !lampMoving;

	if (key == GLFW_KEY_R && action == GLFW_PRESS)
	{
		viewAzimuth = 1.2f;
		viewPolar = 0.45f;
		viewDistance = 950.0f;
		lampAngle = 0.5f;
	}

	if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS)
		glfwSetWindowShouldClose(window, GL_TRUE);
}
