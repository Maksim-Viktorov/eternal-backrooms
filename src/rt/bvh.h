#pragma once

#include <glm/glm.hpp>

#include <cstdint>
#include <vector>

// A ray: the points origin + t * direction. The inverse of the direction is kept for the slab test.
struct Ray {
	glm::vec3 origin;
	glm::vec3 direction;    // unit length
	glm::vec3 inverse;      // 1 / direction, with zeros replaced by a tiny number, so the slab test never meets 0 * infinity
};
Ray MakeRay(glm::vec3 origin, glm::vec3 direction);

// The slab test (Kay and Kajiya 1986): whether the ray meets the box [lo, hi] for some t in [tMin, tMax].
// A box is where three slabs overlap, one between two parallel planes for each axis; the ray is inside the box
// from the last moment it has entered a slab to the first moment it leaves one. tNear is where it enters.
inline bool HitsBox(const Ray &ray, glm::vec3 lo, glm::vec3 hi, float tMin, float tMax, float &tNear) {
	glm::vec3 t0 = (lo - ray.origin) * ray.inverse, t1 = (hi - ray.origin) * ray.inverse;
	glm::vec3 enter = glm::min(t0, t1), leave = glm::max(t0, t1);
	tNear = glm::max(glm::max(enter.x, enter.y), glm::max(enter.z, tMin));
	float tFar = glm::min(glm::min(leave.x, leave.y), glm::min(leave.z, tMax));
	return tNear <= tFar;
}

// Where a ray meets a triangle (Moller and Trumbore 1997): t along the ray, and the barycentric coordinates u, v
// of the point, which is (1 - u - v) a + u b + v c. Both sides of the triangle count.
bool HitsTriangle(const Ray &ray, glm::vec3 a, glm::vec3 edge1, glm::vec3 edge2, float &t, float &u, float &v);

// A bounding volume hierarchy over a triangle mesh: a tree of boxes, each holding the triangles of its two children,
// so that a ray only tests the triangles in the boxes it passes through. Built with the surface area heuristic
// (Wald 2007): each box is split where the expected cost of tracing a ray through the two halves is lowest,
// a half's chance of being hit by a ray being proportional to its surface area.
class Bvh {
public:
	struct Hit {
		float t;
		uint32_t triangle;    // index into the mesh's triangles (indices / 3)
		float u, v;           // barycentric coordinates, as for HitsTriangle
	};

	// Build over the triangles of a mesh: three indices into positions per triangle
	void build(const std::vector<glm::vec3> &positions, const std::vector<uint32_t> &indices);

	// The same triangles with their corners moved, as a skeleton moves a skinned mesh: new boxes round the same tree,
	// from the leaves up. Much cheaper than building it again, and nearly as fast to trace while the triangles stay
	// near the ones they were built with.
	void refit(const std::vector<glm::vec3> &positions, const std::vector<uint32_t> &indices);

	// The nearest triangle the ray meets with t in [tMin, tMax). On a hit, tMax becomes its t.
	bool intersect(const Ray &ray, float tMin, float &tMax, Hit &hit) const;

	// The box around the whole mesh
	glm::vec3 lo() const { return nodes_.empty() ? glm::vec3(0.0f) : nodes_[0].lo; }
	glm::vec3 hi() const { return nodes_.empty() ? glm::vec3(0.0f) : nodes_[0].hi; }

	int nodeCount() const { return (int)nodes_.size(); }
	int depth() const { return depth_; }

private:
	// A box of the tree. A leaf holds `count` triangles from `first` on; an inner node has count 0, its first child
	// right after it, and its second child at `first`.
	struct Node {
		glm::vec3 lo;
		uint32_t first;
		glm::vec3 hi;
		uint32_t count;
	};

	void split(uint32_t node, uint32_t begin, uint32_t end, int depth, std::vector<glm::vec3> &centres,
		std::vector<glm::vec3> &los, std::vector<glm::vec3> &his);

	std::vector<Node> nodes_;
	// The triangles in the order of the leaves: corner a and two edges, ready for Moller and Trumbore's test
	std::vector<glm::vec3> a_, edge1_, edge2_;
	std::vector<uint32_t> triangle_;    // which triangle of the mesh each one is
	int depth_ = 0;
};
