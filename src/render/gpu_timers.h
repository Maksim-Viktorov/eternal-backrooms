#pragma once

#include <glad/gl.h>

// How long each pass of a frame takes on the GPU, from OpenGL timer queries. A query's answer is read three frames
// after it was asked, when the GPU has long finished that frame, so reading it never makes the CPU wait.
class GpuTimers {
public:
	enum Pass { Shadows, GBuffer, AmbientOcclusion, Lighting, Specular, Bloom, ToneMapping, Fxaa, passCount };

	GpuTimers();     // needs an OpenGL context
	~GpuTimers();
	GpuTimers(const GpuTimers &) = delete;
	GpuTimers &operator=(const GpuTimers &) = delete;

	// Around each pass of a frame; passes cannot overlap
	void begin(Pass pass);
	void end();
	// After the last pass of a frame: collects the answers that are ready
	void endFrame();

	static const char *Name(Pass pass);
	float recentMs(Pass pass) const { return recent_[pass]; }        // smoothed over about the last second
	float lastMs(Pass pass) const { return last_[pass]; }            // in the latest frame answered (0 if skipped there)
	float averageMs(Pass pass) const { return count_[pass] > 0 ? (float)(total_[pass] / count_[pass]) : 0.0f; }    // since the start
	float slowestMs(Pass pass) const { return slowest_[pass]; }      // since the start

private:
	static const int framesInFlight = 4;
	GLuint queries_[framesInFlight][passCount];
	bool asked_[framesInFlight][passCount] = {};
	int frame_ = 0;
	Pass current_ = passCount;
	float recent_[passCount] = {}, last_[passCount] = {}, slowest_[passCount] = {};
	double total_[passCount] = {};
	int count_[passCount] = {};
};
