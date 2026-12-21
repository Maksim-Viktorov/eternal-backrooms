#pragma once

#include <anim/model.h>
#include <app/camera.h>
#include <creatures/moths.h>
#include <render/ambient_occlusion.h>
#include <render/auto_exposure.h>
#include <render/bloom.h>
#include <render/gpu_timers.h>
#include <render/light_grid.h>
#include <render/shadows.h>
#include <rt/probes.h>
#include <rt/specular.h>
#include <world/chunk_mesh.h>

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <vector>

class World;

// The debug views (key 6): the final picture, or one of the things it is made of. shaders/debug.frag numbers
// them the same way, up to Specular. Gi (the bounced light alone) and Probes (the final picture with the light
// probes as balls) are tone mapped like the final picture; Skeleton is the final picture with the creatures' bones
// drawn over it.
enum class View { Final, Albedo, Normals, Roughness, Emission, Depth, AmbientOcclusion, Bloom, ShadowMaps, Specular, Gi, Probes, Map, Skeleton, count };
const char *ViewName(View view);    // as --view takes it: "final", "albedo", ...

// What to draw, besides the maze itself
struct RenderSettings {
	bool flashlight = false;
	Occlusion occlusion = Occlusion::Gtao;
	bool bloom = true;
	bool rayTracing = true;    // the specular layer (rt/specular.h)
	bool gi = true;            // the bounced light from the light probes (rt/probes.h), else the light grid's stand-in
	bool shadows = true;       // the shadow maps of the panels and the flashlight; without them only walls block light
	View view = View::Final;
	float brightness = 1.0f;   // of the whole picture: 0 is black, for the cut to black when the player is caught
};

// A skinned mesh to draw this frame: one of those the renderer holds (Renderer::addSkinnedMesh), where it stands, and
// the skinning matrices of its pose (src/anim/pose.h)
struct SkinnedInstance {
	int mesh;
	glm::mat4 model;                    // from the mesh's own space to the world's, measured from the floating origin
	std::vector<glm::mat4> skinning;    // at most 64
	int material;                       // in the Material list of world/chunk_mesh.h
};

// What lives in the maze this frame, as the renderer draws it (src/creatures/)
struct Life {
	std::vector<SkinnedInstance> skinned;
	std::vector<Moths::Instance> moths;    // drawn all at once (shaders/instanced.vert)
	std::vector<glm::vec3> bones;          // for the skeleton view: pairs of points, each a bone, measured from the origin
	glm::vec3 eaterPosition = glm::vec3(0.0f);    // the panels within eaterReach metres of here fail (render/light_grid.h)
	float eaterReach = 0.0f;
};

// Draws the maze in passes (deferred shading):
//   1. G-buffer: every visible chunk is drawn once, and the creatures, and each pixel records what its surface is:
//      albedo, normal, roughness, the light it gives off, and depth
//   2. ambient occlusion, at half resolution, from the G-buffer's depth and normals
//   3. lighting: one full-screen pass lights every pixel from those records, in HDR (16-bit floats),
//      so the cost of lighting does not multiply with the number of objects drawn, with the bounced light from the
//      light probes, which the CPU's worker threads ray trace in the background; then the specular layer,
//      ray traced on the CPU meanwhile, is laid over the mirrors and wet floors, and the see-through surfaces
//      (water, and the lilies' glass) are drawn over the picture
//   4. bloom: the glow around bright lights, from the lit picture
//   5. tone mapping: from HDR to the screen's 0..1, with the glow mixed in, at an exposure that adapts to the picture,
//      and gamma
//   6. FXAA: jagged edges smoothed, and a little film grain, into the target
//   7. a debug view, if one is chosen, then shows what the picture is made of instead of the picture
// The map view is drawn in a single pass instead, straight into the target.
class Renderer {
public:
	// Needs an OpenGL context: loads the shaders and the materials, the monster's skin among them, and holds the
	// monster's mesh as skinned mesh 0
	explicit Renderer(const SkinnedModel &monster);
	~Renderer();
	Renderer(const Renderer &) = delete;
	Renderer &operator=(const Renderer &) = delete;

	// Hold a skinned mesh, to draw as SkinnedInstance::mesh; returns its number
	int addSkinnedMesh(const std::vector<SkinnedVertex> &vertices, const std::vector<uint32_t> &indices);
	static const int monsterMesh = 0;

	// Draw a frame into the frame buffer `target` (0 for the window), width x height pixels, with what lives in the maze.
	// time is in seconds of game time, for the flickering panels.
	void render(const World &world, const Camera &camera, float time, const RenderSettings &settings, const Life &life,
		GLuint target, int width, int height);

	// The map view: the maze from above, each chunk coloured by its zone, and the player as a red dot
	void renderMap(const World &world, const Camera &camera, GLuint target, int width, int height);

	// How long each pass of render() takes on the GPU
	const GpuTimers &timers() const { return timers_; }

	// The ray tracer's part of the frame, with its snapshot of the last frame drawn
	Specular &specular() { return specular_; }
	// The light probes, which count their updates and rays
	const ProbeField &probes() const { return probes_; }
	// The light grid as the last frame drew it: each nearby cell's panel and how brightly it shone (for the sound)
	const LightGrid &lightGrid() const { return lightGrid_; }

	// The last frame's lit picture in HDR, before bloom and tone mapping: width x height pixels, rows from the bottom
	void readHdr(std::vector<glm::vec3> &pixels) const;

private:
	struct SkinnedMesh {
		GLuint vertexArray = 0, buffers[2] = {};
		GLsizei indexCount = 0;
	};
	struct SkinnedProgram {
		GLuint id = 0;
		GLint viewProjection, model, joints, meshMaterial, gridCorner, panelLight;
	};

	void resize(int width, int height);    // (re)creates the render targets
	void freeTargets();
	// Draw the skinned meshes with a program made from shaders/skinned.vert
	void drawSkinned(const std::vector<SkinnedInstance> &skinned, const SkinnedProgram &program, const glm::mat4 &viewProjection);

	int width_ = 0, height_ = 0;
	GLuint materials_ = 0;                  // texture array, one layer per material
	GLuint emptyVertexArray_ = 0;           // full-screen passes make their triangle from gl_VertexID alone
	GLuint rawDepthSampler_ = 0;            // reads a shadow map's depths themselves, without comparison

	// The G-buffer: three colour targets and depth
	GLuint gBuffer_ = 0, gAlbedo_ = 0, gNormal_ = 0, gEmission_ = 0, gDepth_ = 0;
	// The lit picture, in HDR; and it again with the G-buffer's depth, for the see-through surfaces
	GLuint hdrBuffer_ = 0, hdrColour_ = 0, transparentBuffer_ = 0;
	// The tone-mapped picture, before FXAA
	GLuint ldrBuffer_ = 0, ldrColour_ = 0;

	LightGrid lightGrid_;
	Shadows shadows_;
	AmbientOcclusion ambientOcclusion_;
	Bloom bloom_;
	AutoExposure autoExposure_;
	float lastTime_ = 0.0f;    // the time of the last frame drawn, for the exposure's adaptation
	GpuTimers timers_;
	// The ray tracer's worker threads and its copy of the materials' textures, which its parts share
	JobPool rayPool_;
	MaterialTextures cpuMaterials_;
	Specular specular_;
	ProbeField probes_;
	GLuint probeAtlas_ = 0;    // the probes' irradiance maps, as the lighting pass reads them

	// The glass lily's mesh: its stem is drawn with the maze, its glass after the lighting (world/props.h)
	GLuint lilyVertexArray_ = 0, lilyBuffers_[2] = {};
	GLsizei lilyStemIndices_ = 0, lilyIndices_ = 0;
	// The water over the pools near the camera, made again each frame from the ray tracer's snapshot
	GLuint waterVertexArray_ = 0, waterBuffer_ = 0;
	std::vector<WorldVertex> water_;
	// The ball that shows a light probe in the probes view
	GLuint ballVertexArray_ = 0, ballBuffers_[2] = {};
	GLsizei ballIndices_ = 0;
	std::vector<SkinnedMesh> skinnedMeshes_;
	std::vector<TracedSkin> tracedSkins_;    // the same meshes, for the ray tracer

	struct {
		GLuint id = 0;
		GLint viewProjection, chunkOffset, gridCorner, panelLight;
	} gBufferProgram_;
	SkinnedProgram skinnedProgram_;          // into the G-buffer
	SkinnedProgram skinnedShadowProgram_;    // into the flashlight's shadow map
	SkinnedProgram mothProgram_;             // the moths, from shaders/instanced.vert, into the G-buffer
	GLuint mothVertexArray_ = 0, mothBuffers_[3] = {};    // the mesh's vertices and indices, and the moths this frame
	GLsizei mothIndices_ = 0;
	GLuint skeletonProgram_ = 0, skeletonVertexArray_ = 0, skeletonBuffer_ = 0;    // the skeleton view's lines
	GLint skeletonViewProjection_ = -1, skeletonColour_ = -1;
	struct {
		GLuint id = 0;
		GLint inverseViewProjection, cameraPosition, gridCorner, panelLight, bounceLight;
		GLint flashlightLight, flashlightPosition, flashlightDirection, flashlightViewProjection;
		GLint occlusionOn, giOn, giOnly, probeCorner, probeSlotOffset;
	} lightingProgram_;
	struct {
		GLuint id = 0;
		GLint inverseViewProjection, cameraPosition, layerScale;
	} specularBlendProgram_;
	struct {
		GLuint id = 0;
		GLint viewProjection, chunkOffset, cameraPosition, layerScale, specularDrawn;
	} transparentProgram_;
	struct {
		GLuint id = 0;
		GLint viewProjection, probeCorner, probeSlotOffset;
	} probesProgram_;
	struct {
		GLuint id = 0;
		GLint bloomStrength;
	} toneMapProgram_;
	struct {
		GLuint id = 0;
		GLint pixel, frame, brightness;
	} fxaaProgram_;
	GLuint frame_ = 0;    // counts the frames drawn, for the grain
	struct {
		GLuint id = 0;
		GLint viewProjection, chunkOffset, zoneTint, chunkShade, playerPosition;
	} mapProgram_;
	struct {
		GLuint id = 0;
		GLint view, inverseViewProjection, cameraPosition, flashlightDrawn, panelSlotsDrawn, occlusionOn, bloomOn, specularDrawn, layerScale;
	} debugProgram_;
};
