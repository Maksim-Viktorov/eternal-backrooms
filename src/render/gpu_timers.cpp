#include <render/gpu_timers.h>

#include <algorithm>

GpuTimers::GpuTimers() {
	glGenQueries(framesInFlight * passCount, &queries_[0][0]);
}

GpuTimers::~GpuTimers() {
	glDeleteQueries(framesInFlight * passCount, &queries_[0][0]);
}

const char *GpuTimers::Name(Pass pass) {
	static const char *names[passCount] = { "shadows", "G-buffer", "AO", "lighting", "specular", "bloom", "tone mapping", "FXAA" };
	return names[pass];
}

void GpuTimers::begin(Pass pass) {
	glBeginQuery(GL_TIME_ELAPSED, queries_[frame_][pass]);
	current_ = pass;
}

void GpuTimers::end() {
	glEndQuery(GL_TIME_ELAPSED);
	asked_[frame_][current_] = true;
	current_ = passCount;
}

void GpuTimers::endFrame() {
	// The oldest frame's answers, which the next frame will ask again
	frame_ = (frame_ + 1) % framesInFlight;
	for (int pass = 0; pass < passCount; ++pass) {
		if (!asked_[frame_][pass]) {
			recent_[pass] *= 0.95f;    // a pass that was skipped, such as ambient occlusion turned off, fades to 0
			last_[pass] = 0.0f;
			continue;
		}
		GLuint64 nanoseconds = 0;
		glGetQueryObjectui64v(queries_[frame_][pass], GL_QUERY_RESULT, &nanoseconds);
		asked_[frame_][pass] = false;
		float ms = (float)(nanoseconds / 1.0e6);
		last_[pass] = ms;
		recent_[pass] = count_[pass] == 0 ? ms : recent_[pass] * 0.95f + ms * 0.05f;
		slowest_[pass] = std::max(slowest_[pass], ms);
		total_[pass] += ms;
		++count_[pass];
	}
}
