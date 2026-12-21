#include <rt/bvh.h>

#include <algorithm>
#include <cmath>
#include <limits>

static const float infinity = std::numeric_limits<float>::infinity();

Ray MakeRay(glm::vec3 origin, glm::vec3 direction) {
	Ray ray;
	ray.origin = origin;
	ray.direction = direction;
	for (int i = 0; i < 3; ++i) {
		float d = direction[i];
		if (std::fabs(d) < 1e-20f) d = d < 0.0f ? -1e-20f : 1e-20f;
		ray.inverse[i] = 1.0f / d;
	}
	return ray;
}

bool HitsTriangle(const Ray &ray, glm::vec3 a, glm::vec3 edge1, glm::vec3 edge2, float &t, float &u, float &v) {
	// Solve origin + t d = a + u edge1 + v edge2 for (t, u, v) by Cramer's rule, with the determinants written as
	// triple products. The determinant is 0 when the ray runs parallel to the triangle's plane.
	glm::vec3 p = glm::cross(ray.direction, edge2);
	float determinant = glm::dot(edge1, p);
	if (std::fabs(determinant) < 1e-12f) return false;
	float inverse = 1.0f / determinant;
	glm::vec3 s = ray.origin - a;
	u = glm::dot(s, p) * inverse;
	if (u < 0.0f || u > 1.0f) return false;
	glm::vec3 q = glm::cross(s, edge1);
	v = glm::dot(ray.direction, q) * inverse;
	if (v < 0.0f || u + v > 1.0f) return false;
	t = glm::dot(edge2, q) * inverse;
	return true;
}

// Half the surface area of a box, which is all the surface area heuristic needs, as only ratios count
static float HalfArea(glm::vec3 lo, glm::vec3 hi) {
	glm::vec3 d = glm::max(hi - lo, glm::vec3(0.0f));
	return d.x * d.y + d.y * d.z + d.z * d.x;
}

static const int binCount = 16;     // candidate splits per axis: the boundaries between 16 bins
static const uint32_t maxLeaf = 8;  // a box with more triangles than this is always split
static const int maxDepth = 60;     // the traversal's stack has room for this

void Bvh::build(const std::vector<glm::vec3> &positions, const std::vector<uint32_t> &indices) {
	const uint32_t n = (uint32_t)(indices.size() / 3);
	nodes_.clear();
	depth_ = 0;
	triangle_.resize(n);
	std::vector<glm::vec3> centres(n), los(n), his(n);
	for (uint32_t i = 0; i < n; ++i) {
		glm::vec3 a = positions[indices[3 * i]], b = positions[indices[3 * i + 1]], c = positions[indices[3 * i + 2]];
		los[i] = glm::min(a, glm::min(b, c));
		his[i] = glm::max(a, glm::max(b, c));
		centres[i] = 0.5f * (los[i] + his[i]);
		triangle_[i] = i;
	}
	if (n == 0) return;
	nodes_.reserve(2 * n);    // a binary tree with n leaves at most has 2n - 1 nodes
	nodes_.push_back(Node());
	split(0, 0, n, 1, centres, los, his);

	// The triangles in the leaves' order, so that a leaf's triangles lie side by side in memory
	a_.resize(n);
	edge1_.resize(n);
	edge2_.resize(n);
	for (uint32_t i = 0; i < n; ++i) {
		uint32_t t = triangle_[i];
		glm::vec3 a = positions[indices[3 * t]], b = positions[indices[3 * t + 1]], c = positions[indices[3 * t + 2]];
		a_[i] = a;
		edge1_[i] = b - a;
		edge2_[i] = c - a;
	}
}

void Bvh::refit(const std::vector<glm::vec3> &positions, const std::vector<uint32_t> &indices) {
	for (size_t i = 0; i < triangle_.size(); ++i) {
		const uint32_t t = triangle_[i];
		const glm::vec3 a = positions[indices[3 * t]], b = positions[indices[3 * t + 1]], c = positions[indices[3 * t + 2]];
		a_[i] = a;
		edge1_[i] = b - a;
		edge2_[i] = c - a;
	}
	// Both children of a node come after it, so going backwards meets every child before its parent
	for (size_t k = nodes_.size(); k-- > 0;) {
		Node &node = nodes_[k];
		if (node.count > 0) {
			glm::vec3 lo(infinity), hi(-infinity);
			for (uint32_t i = node.first; i < node.first + node.count; ++i) {
				const glm::vec3 a = a_[i], b = a + edge1_[i], c = a + edge2_[i];
				lo = glm::min(lo, glm::min(a, glm::min(b, c)));
				hi = glm::max(hi, glm::max(a, glm::max(b, c)));
			}
			node.lo = lo;
			node.hi = hi;
		} else {
			const Node &first = nodes_[k + 1], &second = nodes_[node.first];
			node.lo = glm::min(first.lo, second.lo);
			node.hi = glm::max(first.hi, second.hi);
		}
	}
}

void Bvh::split(uint32_t node, uint32_t begin, uint32_t end, int depth, std::vector<glm::vec3> &centres,
	std::vector<glm::vec3> &los, std::vector<glm::vec3> &his) {
	depth_ = std::max(depth_, depth);
	glm::vec3 lo(infinity), hi(-infinity), centreLo(infinity), centreHi(-infinity);
	for (uint32_t i = begin; i < end; ++i) {
		uint32_t t = triangle_[i];
		lo = glm::min(lo, los[t]);
		hi = glm::max(hi, his[t]);
		centreLo = glm::min(centreLo, centres[t]);
		centreHi = glm::max(centreHi, centres[t]);
	}
	nodes_[node].lo = lo;
	nodes_[node].hi = hi;
	nodes_[node].first = begin;
	nodes_[node].count = end - begin;
	const uint32_t count = end - begin;
	if (count <= 2 || depth >= maxDepth) return;    // a leaf

	// Sort the triangles' centres into bins along each axis, and price every boundary between bins as a split.
	// The cost of a split, up to constant factors: the area of each half times its number of triangles.
	struct Bin {
		glm::vec3 lo = glm::vec3(infinity), hi = glm::vec3(-infinity);
		uint32_t count = 0;
	};
	float bestCost = infinity;
	int bestAxis = -1, bestBoundary = 0;
	for (int axis = 0; axis < 3; ++axis) {
		float extent = centreHi[axis] - centreLo[axis];
		if (extent < 1e-9f) continue;
		const float scale = binCount / extent;
		Bin bins[binCount];
		for (uint32_t i = begin; i < end; ++i) {
			uint32_t t = triangle_[i];
			int b = std::min(binCount - 1, (int)((centres[t][axis] - centreLo[axis]) * scale));
			bins[b].count++;
			bins[b].lo = glm::min(bins[b].lo, los[t]);
			bins[b].hi = glm::max(bins[b].hi, his[t]);
		}
		// Boundary k splits bins [0, k) from [k, binCount)
		float leftCost[binCount];
		glm::vec3 boxLo(infinity), boxHi(-infinity);
		uint32_t triangles = 0;
		for (int k = 1; k < binCount; ++k) {
			boxLo = glm::min(boxLo, bins[k - 1].lo);
			boxHi = glm::max(boxHi, bins[k - 1].hi);
			triangles += bins[k - 1].count;
			leftCost[k] = triangles == 0 ? infinity : HalfArea(boxLo, boxHi) * triangles;
		}
		boxLo = glm::vec3(infinity);
		boxHi = glm::vec3(-infinity);
		triangles = 0;
		for (int k = binCount - 1; k >= 1; --k) {
			boxLo = glm::min(boxLo, bins[k].lo);
			boxHi = glm::max(boxHi, bins[k].hi);
			triangles += bins[k].count;
			if (triangles == 0) continue;
			float cost = leftCost[k] + HalfArea(boxLo, boxHi) * triangles;
			if (cost < bestCost) {
				bestCost = cost;
				bestAxis = axis;
				bestBoundary = k;
			}
		}
	}

	// Splitting costs a box test (counted as one triangle test over the whole box) plus the halves' triangle tests;
	// not splitting costs testing every triangle. A small box is kept as a leaf when that is cheaper.
	const float area = HalfArea(lo, hi);
	if (bestAxis < 0 && count <= maxLeaf) return;
	if (bestAxis >= 0 && area + bestCost >= area * count && count <= maxLeaf) return;

	uint32_t middle;
	if (bestAxis >= 0) {
		const float scale = binCount / (centreHi[bestAxis] - centreLo[bestAxis]);
		auto inLeft = [&](uint32_t t) {
			return std::min(binCount - 1, (int)((centres[t][bestAxis] - centreLo[bestAxis]) * scale)) < bestBoundary;
		};
		middle = (uint32_t)(std::partition(triangle_.begin() + begin, triangle_.begin() + end, inLeft) - triangle_.begin());
	} else {
		middle = begin + count / 2;    // every centre in the same place: any split will do
	}
	if (middle == begin || middle == end) middle = begin + count / 2;

	const uint32_t left = (uint32_t)nodes_.size();    // always node + 1, as the tree is built depth first
	nodes_.push_back(Node());
	split(left, begin, middle, depth + 1, centres, los, his);
	const uint32_t right = (uint32_t)nodes_.size();
	nodes_.push_back(Node());
	split(right, middle, end, depth + 1, centres, los, his);
	nodes_[node].first = right;
	nodes_[node].count = 0;
}

bool Bvh::intersect(const Ray &ray, float tMin, float &tMax, Hit &hit) const {
	if (nodes_.empty()) return false;
	float tNear;
	if (!HitsBox(ray, nodes_[0].lo, nodes_[0].hi, tMin, tMax, tNear)) return false;

	// Boxes still to visit, each with where the ray enters it; the nearer child is visited first,
	// so that a hit found early lets farther boxes be skipped
	uint32_t stack[maxDepth + 2];
	float stackNear[maxDepth + 2];
	int top = 0;
	stack[top] = 0;
	stackNear[top++] = tNear;
	bool found = false;
	while (top > 0) {
		--top;
		if (stackNear[top] > tMax) continue;
		const uint32_t index = stack[top];
		const Node &node = nodes_[index];
		if (node.count > 0) {
			for (uint32_t i = node.first; i < node.first + node.count; ++i) {
				float t, u, v;
				if (HitsTriangle(ray, a_[i], edge1_[i], edge2_[i], t, u, v) && t >= tMin && t < tMax) {
					tMax = t;
					hit.t = t;
					hit.triangle = triangle_[i];
					hit.u = u;
					hit.v = v;
					found = true;
				}
			}
			continue;
		}
		const uint32_t left = index + 1, right = node.first;
		float tLeft, tRight;
		bool hitsLeft = HitsBox(ray, nodes_[left].lo, nodes_[left].hi, tMin, tMax, tLeft);
		bool hitsRight = HitsBox(ray, nodes_[right].lo, nodes_[right].hi, tMin, tMax, tRight);
		if (hitsLeft && hitsRight) {
			bool leftFirst = tLeft <= tRight;
			stack[top] = leftFirst ? right : left;
			stackNear[top++] = leftFirst ? tRight : tLeft;
			stack[top] = leftFirst ? left : right;
			stackNear[top++] = leftFirst ? tLeft : tRight;
		} else if (hitsLeft) {
			stack[top] = left;
			stackNear[top++] = tLeft;
		} else if (hitsRight) {
			stack[top] = right;
			stackNear[top++] = tRight;
		}
	}
	return found;
}
