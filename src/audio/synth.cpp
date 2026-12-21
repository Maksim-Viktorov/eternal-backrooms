#include <audio/synth.h>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Synth {

namespace {

const float pi = 3.14159265f;
const float twoPi = 6.2831853f;

// White noise, from a small random number generator (xorshift, Marsaglia 2003), so that a sound comes out the same
// every time it is made
class Noise {
public:
	explicit Noise(uint32_t seed) : state_(seed * 2654435761u + 0x9E3779B9u) {}
	float operator()() {    // in [-1, 1)
		state_ ^= state_ << 13;
		state_ ^= state_ >> 17;
		state_ ^= state_ << 5;
		return (float)(state_ >> 8) / 8388608.0f - 1.0f;
	}
	float unit() { return 0.5f * ((*this)() + 1.0f); }    // in [0, 1)

private:
	uint32_t state_;
};

// A one-pole low-pass filter: each output moves the same share of the way towards the input, which smooths away the
// frequencies above `cutoff` (in Hz)
class LowPass {
public:
	explicit LowPass(float cutoff) { set(cutoff); }
	void set(float cutoff) { a_ = 1.0f - std::exp(-twoPi * cutoff / sampleRate); }
	float operator()(float x) {
		y_ += a_ * (x - y_);
		return y_;
	}

private:
	float a_ = 1.0f, y_ = 0.0f;
};

// A band-pass filter, which keeps the frequencies near `centre` (in Hz), the more narrowly the higher q is: a biquad
// from Bristow-Johnson's Audio EQ Cookbook, scaled so that the centre passes unchanged
class BandPass {
public:
	BandPass(float centre, float q) {
		const float w = twoPi * centre / sampleRate, alpha = std::sin(w) / (2.0f * q), a0 = 1.0f + alpha;
		b0_ = alpha / a0;
		a1_ = -2.0f * std::cos(w) / a0;
		a2_ = (1.0f - alpha) / a0;
	}
	float operator()(float x) {
		const float y = b0_ * (x - x2_) - a1_ * y1_ - a2_ * y2_;
		x2_ = x1_;
		x1_ = x;
		y2_ = y1_;
		y1_ = y;
		return y;
	}

private:
	float b0_, a1_, a2_, x1_ = 0.0f, x2_ = 0.0f, y1_ = 0.0f, y2_ = 0.0f;
};

// How loud a sound is `t` seconds after it starts: rising over `attack` seconds, then dying away, to 37% every `decay`
// seconds
float Envelope(float t, float attack, float decay) {
	if (t < 0.0f) return 0.0f;
	if (t < attack) return t / attack;
	return std::exp(-(t - attack) / decay);
}

// A smooth swell from `from` to `to` seconds (a sine squared), and 0 outside
float Window(float t, float from, float to) {
	if (t <= from || t >= to) return 0.0f;
	const float s = std::sin(pi * (t - from) / (to - from));
	return s * s;
}

Samples Silence(float seconds) {
	return Samples((size_t)(seconds * sampleRate), 0.0f);
}

// sin(2 pi f t + phase) at sample i, for a whole number f of hertz. The phase is counted in whole numbers of samples,
// so the wave is exactly the same one second later.
float WholeSine(int frequency, int i, float phase) {
	const int64_t along = ((int64_t)frequency * i) % sampleRate;
	return std::sin(twoPi * (float)along / sampleRate + phase);
}

// Scale a sound so that its largest sample is `peak`
void Normalise(Samples &samples, float peak) {
	const float largest = Peak(samples);
	if (largest > 0.0f) {
		for (float &s : samples) s *= peak / largest;
	}
}

// Finish a sound that plays once: take out the slow drift below 30 Hz, which a speaker cannot play, fade the first and
// last 2 ms so that it starts and ends at zero (a jump to or from silence clicks), and scale it to `peak`
void Finish(Samples &samples, float peak) {
	LowPass drift(30.0f);
	for (float &s : samples) s -= drift(s);
	const size_t fade = std::min(samples.size() / 2, (size_t)(0.002f * sampleRate));
	for (size_t i = 0; i < fade; ++i) {
		const float w = (float)i / (float)fade;
		samples[i] *= w;
		samples[samples.size() - 1 - i] *= w;
	}
	Normalise(samples, peak);
}

}

Samples Hum() {
	Samples samples = Silence(1.0f);
	Noise noise(1);
	struct Part {
		int frequency;
		float amplitude, phase;
	};
	std::vector<Part> parts;
	// The ballast's buzz: 100 Hz and its harmonics up to 2 kHz, weaker the higher, the odd ones stronger
	for (int n = 1; n <= 20; ++n) parts.push_back({ 100 * n, (n % 2 == 1 ? 1.0f : 0.5f) / std::pow((float)n, 1.2f), twoPi * noise.unit() });
	parts.push_back({ 50, 0.3f, 0.0f });    // a little of the mains itself
	// The hiss: faint waves at 60 random whole frequencies between 2 and 7 kHz, which together sound like noise, but
	// repeat every second like the rest
	for (int n = 0; n < 60; ++n) parts.push_back({ 2000 + (int)(5000.0f * noise.unit()), 0.012f, twoPi * noise.unit() });
	for (int i = 0; i < sampleRate; ++i) {
		float sum = 0.0f;
		for (const Part &p : parts) sum += p.amplitude * WholeSine(p.frequency, i, p.phase);
		samples[i] = sum;
	}
	// Rounded off at the peaks (tanh), as a ballast's core saturates, which makes the buzz rougher
	Normalise(samples, 1.0f);
	for (float &s : samples) s = std::tanh(1.8f * s);
	Normalise(samples, 0.5f);
	return samples;
}

Samples Crackle(int variant) {
	Noise noise(100 + variant);
	const float length = 0.18f + 0.12f * noise.unit();
	Samples samples = Silence(length);
	LowPass tone(2500.0f + 2000.0f * noise.unit());
	float click = 0.0f, saw = 0.0f;
	bool arcing = true;
	const size_t flip = sampleRate / 50;    // the arc may strike or fail 50 times a second
	for (size_t i = 0; i < samples.size(); ++i) {
		const float t = (float)i / sampleRate;
		if (i % flip == 0) arcing = noise.unit() < 0.6f;
		// Clicks: sharp spikes at random, about 250 a second, each gone within a few samples
		if (noise.unit() < 250.0f / sampleRate) click += noise() > 0.0f ? 1.0f : -1.0f;
		click *= 0.7f;
		// The arc's buzz while it holds: a saw wave at 100 Hz, twice the mains, with noise
		saw += 100.0f / sampleRate;
		if (saw >= 1.0f) saw -= 1.0f;
		const float buzz = arcing ? 0.5f * (2.0f * saw - 1.0f) + 0.3f * noise() : 0.0f;
		samples[i] = Envelope(t, 0.003f, length / 3.0f) * (click + tone(buzz));
	}
	Finish(samples, 0.8f);
	return samples;
}

Samples Footstep(int variant) {
	Noise noise(200 + variant);
	Samples samples = Silence(0.35f);
	LowPass thud(160.0f + 60.0f * noise.unit());
	BandPass squelch(700.0f + 500.0f * noise.unit(), 1.5f);
	const float thump = 70.0f + 20.0f * noise.unit();     // Hz
	const float bubble = 18.0f + 14.0f * noise.unit();    // Hz: how fast the squelch flutters
	for (size_t i = 0; i < samples.size(); ++i) {
		const float t = (float)i / sampleRate;
		// The heel lands: low noise and a short low tone
		const float heel = 4.0f * thud(noise()) * Envelope(t, 0.004f, 0.04f) + 0.3f * std::sin(twoPi * thump * t) * Envelope(t, 0.002f, 0.05f);
		// The water in the carpet squelches out as the weight rolls on: noise round a middle frequency, fluttering
		const float wet = squelch(noise()) * Window(t, 0.02f, 0.25f) * (0.6f + 0.4f * std::sin(twoPi * bubble * t));
		samples[i] = heel + 2.0f * wet;
	}
	Finish(samples, 0.7f);
	return samples;
}

Samples Heartbeat() {
	Samples samples = Silence(0.7f);
	float lub = 0.0f, dub = 0.0f;    // the two thumps' phases, in radians
	for (size_t i = 0; i < samples.size(); ++i) {
		const float t = (float)i / sampleRate, t2 = t - 0.28f;
		// Each thump falls in pitch as it dies away: lub from 65 to 40 Hz, and dub, 0.28 s later, from 80 to 50 Hz
		lub += twoPi * (40.0f + 25.0f * std::exp(-t / 0.05f)) / sampleRate;
		if (t2 > 0.0f) dub += twoPi * (50.0f + 30.0f * std::exp(-t2 / 0.04f)) / sampleRate;
		const float x = std::sin(lub) * Envelope(t, 0.01f, 0.08f) + 0.7f * std::sin(dub) * Envelope(t2, 0.008f, 0.06f);
		// Saturated, which adds overtones: a laptop's speakers cannot play 40 Hz, but they can play its overtones
		samples[i] = std::tanh(3.0f * x);
	}
	Finish(samples, 0.9f);
	return samples;
}

Samples Breath() {
	Noise noise(300);
	Samples samples = Silence(3.0f);
	BandPass in(1600.0f, 0.8f), out(450.0f, 0.9f);
	for (size_t i = 0; i < samples.size(); ++i) {
		const float t = (float)i / sampleRate;
		// In: a hiss that swells and fades. Out: lower and longer, with a rattle in the throat 32 times a second, and
		// a low voiced growl.
		const float rattle = 0.5f + 0.5f * std::sin(twoPi * 32.0f * t);
		const float inhale = Window(t, 0.1f, 1.1f) * in(noise());
		const float exhale = Window(t, 1.3f, 2.9f) * (1.6f * out(noise()) * (0.4f + 0.6f * rattle) + 0.15f * std::sin(twoPi * 75.0f * t) * rattle);
		samples[i] = inhale + exhale;
	}
	Normalise(samples, 0.7f);
	return samples;
}

Samples HeavyStep(int variant) {
	Noise noise(400 + variant);
	Samples samples = Silence(0.5f);
	LowPass thud(120.0f + 40.0f * noise.unit());
	BandPass scrape(2200.0f + 1200.0f * noise.unit(), 1.2f);
	const float tone = 48.0f + 10.0f * noise.unit();    // Hz
	for (size_t i = 0; i < samples.size(); ++i) {
		const float t = (float)i / sampleRate;
		const float impact = 8.0f * thud(noise()) * Envelope(t, 0.005f, 0.09f) + 0.8f * std::sin(twoPi * tone * t) * Envelope(t, 0.003f, 0.12f);
		const float drag = 0.8f * scrape(noise()) * Window(t, 0.04f, 0.2f);
		samples[i] = std::tanh(2.0f * impact) + drag;
	}
	Finish(samples, 0.9f);
	return samples;
}

Samples Sting() {
	Noise noise(500);
	Samples samples = Silence(2.6f);
	// Four saw waves that clash: G2, A flat 2 a semitone above it, C sharp 3 a tritone above it, and D3
	const float notes[4] = { 98.0f, 103.83f, 138.59f, 146.83f };
	float phase[4] = {};
	LowPass filter(300.0f);
	for (size_t i = 0; i < samples.size(); ++i) {
		const float t = (float)i / sampleRate;
		const float swell = Envelope(t, 0.08f, 0.8f);
		float chord = 0.0f;
		for (int n = 0; n < 4; ++n) {
			phase[n] += notes[n] * (1.0f + 0.003f * std::sin(twoPi * (0.7f + n) * t)) / sampleRate;    // a slow waver
			phase[n] -= std::floor(phase[n]);
			chord += 2.0f * phase[n] - 1.0f;
		}
		filter.set(200.0f + 3500.0f * swell);    // brighter while louder, as a struck string is
		samples[i] = swell * filter(0.25f * chord) + 0.6f * noise() * Envelope(t, 0.002f, 0.05f);
	}
	Finish(samples, 0.8f);
	return samples;
}

Samples Strike() {
	Noise noise(600);
	Samples samples = Silence(2.0f);
	LowPass crack(5000.0f), rumble(90.0f);
	float phase = 0.0f;
	for (size_t i = 0; i < samples.size(); ++i) {
		const float t = (float)i / sampleRate;
		phase += twoPi * (32.0f + 40.0f * std::exp(-t / 0.15f)) / sampleRate;    // falling from 72 to 32 Hz
		const float boom = std::sin(phase) * Envelope(t, 0.004f, 0.45f) + 6.0f * rumble(noise()) * Envelope(t, 0.01f, 0.6f);
		samples[i] = std::tanh(2.5f * boom) + 1.5f * crack(noise()) * Envelope(t, 0.001f, 0.03f);
	}
	Finish(samples, 0.95f);
	return samples;
}

float Peak(const Samples &samples) {
	float peak = 0.0f;
	for (float s : samples) peak = std::max(peak, std::fabs(s));
	return peak;
}

float Rms(const Samples &samples) {
	double sum = 0.0;
	for (float s : samples) sum += (double)s * s;
	return samples.empty() ? 0.0f : (float)std::sqrt(sum / samples.size());
}

}
