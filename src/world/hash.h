#pragma once

#include <cstdint>

// Random numbers that depend only on what they are for, so the maze is the same every time.
//
// Every random choice starts from a hash of (seed, a, b, purpose), for example
// (seed, chunk x, chunk z, the chunk's walls). The same inputs give the same bits on any computer,
// so a chunk comes out exactly the same each time it is built, and the two chunks on either side
// of a border build the same wall, because both hash the border's own coordinates.

// SplitMix64's finaliser (Steele, Lea and Flood 2014): every input bit changes about half the output bits
inline uint64_t Mix64(uint64_t x) {
	x ^= x >> 30;
	x *= 0xbf58476d1ce4e5b9ULL;
	x ^= x >> 27;
	x *= 0x94d049bb133111ebULL;
	x ^= x >> 31;
	return x;
}

// What a hash is for, so that different choices about the same chunk are independent
enum class Purpose : uint64_t {
	ZoneDarkness = 1, ZoneGrowth, ZoneWater,
	BorderX, BorderZ,
	Rooms, Loops, Lights, Pillars,
	Pattern,    // the patterns of images made in code
	Mirrors, Puddles, Pools, Props,
	Furniture,    // the props other than the glass lilies
	Moths,        // which ceiling panels have moths round them
};

// One 64-bit hash of a seed, two coordinates and a purpose.
// Mixing after each input makes the order matter, so (a, b) and (b, a) hash differently.
inline uint64_t Hash(uint64_t seed, int64_t a, int64_t b, Purpose purpose) {
	uint64_t h = Mix64(seed ^ 0x9e3779b97f4a7c15ULL);
	h = Mix64(h ^ (uint64_t)a);
	h = Mix64(h ^ (uint64_t)b);
	return Mix64(h ^ (uint64_t)purpose);
}

// The top 24 bits of a hash as a number in [0, 1): exact, because a float has 24 bits of precision
inline float HashToUnit(uint64_t h) {
	return (float)(h >> 40) * (1.0f / 16777216.0f);
}

// A small random number generator for one task, started from a hash (the SplitMix64 generator)
struct Rng {
	uint64_t state;

	explicit Rng(uint64_t seed) : state(seed) {}

	uint64_t next() {
		state += 0x9e3779b97f4a7c15ULL;
		return Mix64(state);
	}

	// A number in [0, 1)
	float uniform() { return HashToUnit(next()); }

	// A whole number in [0, n), by scaling 32 random bits instead of taking a remainder
	int below(int n) { return (int)(((next() >> 32) * (uint64_t)n) >> 32); }

	// True with probability p
	bool chance(float p) { return uniform() < p; }
};

// Division that rounds down, also for negative numbers (C++ rounds towards zero): -1 / 4 is -1, not 0
inline int64_t FloorDiv(int64_t a, int64_t b) {
	int64_t q = a / b;
	if (a % b != 0 && ((a < 0) != (b < 0))) --q;
	return q;
}

// Value noise over the grid of chunks: a random value at every lattice point `spacing` chunks apart,
// blended smoothly in between, so it changes slowly from chunk to chunk. Returns a value in [0, 1).
// (Perlin noise blends random gradients instead of random values; values are enough here.)
inline float ValueNoise(uint64_t seed, int64_t x, int64_t z, int spacing, Purpose purpose) {
	int64_t x0 = FloorDiv(x, spacing), z0 = FloorDiv(z, spacing);
	float fx = (float)(x - x0 * spacing) / spacing;
	float fz = (float)(z - z0 * spacing) / spacing;
	float sx = fx * fx * (3.0f - 2.0f * fx);    // smoothstep, so the blend has no kinks at lattice points
	float sz = fz * fz * (3.0f - 2.0f * fz);
	float v00 = HashToUnit(Hash(seed, x0, z0, purpose));
	float v10 = HashToUnit(Hash(seed, x0 + 1, z0, purpose));
	float v01 = HashToUnit(Hash(seed, x0, z0 + 1, purpose));
	float v11 = HashToUnit(Hash(seed, x0 + 1, z0 + 1, purpose));
	float top = v00 + (v10 - v00) * sx;
	float bottom = v01 + (v11 - v01) * sx;
	return top + (bottom - top) * sz;
}
