#pragma once

struct HiearchyNode;
struct Instance;

struct HierarchyTriangleSoup {
    std::vector<Eigen::Vector3f> Vertices;
    std::vector<uint32_t> Indices; // 3 per triangle
};

bool GatherHierarchyTriangles( HiearchyNode *pRoot,
                               HierarchyTriangleSoup &outSoup );

// LOD0 render object of the instance (stable per model: usable as a cache
// key), or nullptr.
const void *GetInstanceLOD0Object( Instance *pInstance );

// Object-space positions of every LOD0 primitive, one cloud per primitive.
// Skinned primitives are read in bind pose. At most maxPoints per primitive
// (evenly strided). Returns false when nothing could be read.
bool GatherInstancePrimitivePoints(
    Instance *pInstance,
    std::vector<std::vector<Eigen::Vector3f>> &outClouds,
    uint32_t maxPoints );
