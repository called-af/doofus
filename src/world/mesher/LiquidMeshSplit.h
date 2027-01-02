#pragma once

#include <vector>

// Splits a mesher output into opaque and liquid geometry so the renderer can
// draw all opaque terrain first and transparent liquids afterwards.
//
// Vertex layout: [x, y, z, u, v, layer, light, tintU, tintV, liquid]
// `liquid` (attribute 9) is 0 for solid faces and the LiquidType id otherwise.
namespace LiquidMeshSplit {

inline void splitUnindexed(const std::vector<float> &src,
                           std::vector<float> &opaque,
                           std::vector<float> &liquid) {
    opaque.clear();
    liquid.clear();
    opaque.reserve(src.size());

    constexpr size_t kStride = 10;
    const size_t vertexCount = src.size() / kStride;
    for (size_t i = 0; i + 2 < vertexCount; i += 3) {
        const size_t base = i * kStride;
        const bool isLiquid = src[base + 9] != 0.0f;
        std::vector<float> &dst = isLiquid ? liquid : opaque;
        dst.insert(dst.end(), src.begin() + base,
                   src.begin() + base + 3 * kStride);
    }
}

inline void splitIndexed(const std::vector<float> &srcVertices,
                         const std::vector<unsigned int> &srcIndices,
                         std::vector<float> &opaqueVertices,
                         std::vector<unsigned int> &opaqueIndices,
                         std::vector<float> &liquidVertices,
                         std::vector<unsigned int> &liquidIndices) {
    opaqueVertices.clear();
    opaqueIndices.clear();
    liquidVertices.clear();
    liquidIndices.clear();

    constexpr size_t kStride = 10;
    const size_t vertexCount = srcVertices.size() / kStride;
    std::vector<int> opaqueMap(vertexCount, -1);
    std::vector<int> liquidMap(vertexCount, -1);

    const size_t triangleCount = srcIndices.size() / 3;
    for (size_t t = 0; t < triangleCount; ++t) {
        const unsigned int ia = srcIndices[t * 3 + 0];
        const unsigned int ib = srcIndices[t * 3 + 1];
        const unsigned int ic = srcIndices[t * 3 + 2];
        if (ia >= vertexCount || ib >= vertexCount || ic >= vertexCount)
            continue;

        const bool isLiquid = srcVertices[ia * kStride + 9] != 0.0f;
        std::vector<float> &dstVertices =
            isLiquid ? liquidVertices : opaqueVertices;
        std::vector<unsigned int> &dstIndices =
            isLiquid ? liquidIndices : opaqueIndices;
        std::vector<int> &remap = isLiquid ? liquidMap : opaqueMap;

        const unsigned int tri[3] = {ia, ib, ic};
        for (unsigned int oldIndex : tri) {
            int &mapped = remap[oldIndex];
            if (mapped < 0) {
                mapped = static_cast<int>(dstVertices.size() / kStride);
                const size_t base = static_cast<size_t>(oldIndex) * kStride;
                dstVertices.insert(dstVertices.end(),
                                   srcVertices.begin() + base,
                                   srcVertices.begin() + base + kStride);
            }
            dstIndices.push_back(static_cast<unsigned int>(mapped));
        }
    }
}

} // namespace LiquidMeshSplit
