#include "GreedyMesher.h"
#include "../Chunk.h"
#include "../liquid/LiquidType.h"
#include "../liquid/LiquidStorage.h"
#include "../liquid/LiquidRenderer.h"
#include "../climate/FoliageTint.h"
#include <cmath>
#include <iostream>
#include <vector>

// A single cell in the "face mask" — represents one face
// that needs to be rendered at position (u, v) on a specific slice
struct FaceMaskCell {
  BlockType blockType; // block type owning this face
  bool isBackFace;     // false = face faces +axis, true = faces -axis
  int textureLayerId;  // layer index in GL_TEXTURE_2D_ARRAY
  LiquidType liquid;   // owning liquid when blockType == Air
  bool lowerTopEdge;   // true on liquid side faces whose top is exposed to air
  uint8_t volumeTier;  // 0..16 quantized continuous volume (16 = full voxel)
};

// Helper: push 1 vertex to the vertex buffer
// Vertex format: [x, y, z, u, v, textureLayer, light, tintU, tintV]
static inline void pushVertex(std::vector<float> &vertexBuffer, float x,
                              float y, float z, float u, float v,
                              float textureLayer, float light,
                              float tintU, float tintV, float liquid) {
  vertexBuffer.push_back(x);
  vertexBuffer.push_back(y);
  vertexBuffer.push_back(z);

  vertexBuffer.push_back(u);
  vertexBuffer.push_back(v);

  vertexBuffer.push_back(textureLayer);

  vertexBuffer.push_back(light);

  vertexBuffer.push_back(tintU);
  vertexBuffer.push_back(tintV);
  vertexBuffer.push_back(liquid);
}

// Select the texture layer based on block type + face direction
static inline int getTextureLayerForFace(BlockType blockType, int faceAxis,
                                         bool isBackFace) {
  if (blockType == BlockType::Grass) {
    if (faceAxis == 1)
      return isBackFace ? 2 : 0; // Y-axis: top=0, bottom=2
    return 1;                    // side = layer 1
  }
  if (blockType == BlockType::Dirt)
    return 2;
  if (blockType == BlockType::Stone)
    return 3;
  if (blockType == BlockType::Sand)
    return 4;
  if (blockType == BlockType::Basalt)
    return 5;
  if (blockType == BlockType::Obsidian)
    return 7;
  if (blockType == BlockType::Ash)
    return 8;
  if (blockType == BlockType::Cinder)
    return 9;
  if (blockType == BlockType::RedSand)
    return 10;
  if (blockType == BlockType::Sandstone)
    return 11;
  if (blockType == BlockType::Terracotta)
    return 12;
  if (blockType == BlockType::OakLog)
    return (faceAxis == 1) ? 15 : 14;
  if (blockType == BlockType::BirchLog)
    return (faceAxis == 1) ? 17 : 16;
  if (blockType == BlockType::OakLeaves)
    return 18;
  if (blockType == BlockType::BirchLeaves)
    return 19;
  if (blockType == BlockType::PineLeaves)
    return 20;

  // New biome rock palette
  if (blockType == BlockType::MossyStone)
    return 21;
  if (blockType == BlockType::Granite)
    return 22;
  if (blockType == BlockType::Clay)
    return 23;
  if (blockType == BlockType::Siltstone)
    return 24;
  if (blockType == BlockType::Gypsum)
    return 25;
  if (blockType == BlockType::Laterite)
    return 26;
  if (blockType == BlockType::Scoria)
    return 27;
  if (blockType == BlockType::SulfurStone)
    return 28;
  if (blockType == BlockType::SmolderRock)
    return 29;
  if (blockType == BlockType::Snow)
    return 30;
  if (blockType == BlockType::Ice)
    return 31;
  if (blockType == BlockType::FrostStone)
    return 32;

  // Terrace / oasis & mountain gradient palette
  if (blockType == BlockType::Travertine)
    return 33;
  if (blockType == BlockType::BandedSandstone)
    return 34;
  if (blockType == BlockType::OasisMarble)
    return 35;
  if (blockType == BlockType::Schist)
    return 36;
  if (blockType == BlockType::Gneiss)
    return 37;
  if (blockType == BlockType::SummitMarble)
    return 38;
  if (blockType == BlockType::PalmLog)
    return 39;
  if (blockType == BlockType::PalmLeaves)
    return 40;
  if (blockType == BlockType::Coconut)
    return 41;
  return 0;
}

// Emit a single quad (rectangle) as 2 triangles
static void emitQuad(std::vector<float> &vertexBuffer, float p0x, float p0y,
                     float p0z, float p1x, float p1y, float p1z, float p2x,
                     float p2y, float p2z, float p3x, float p3y, float p3z,
                     int faceAxis, bool isBackFace, int quadWidth,
                     int quadHeight, int textureLayerId, int uvOffsetU,
                     int uvOffsetV, float liquid) {
  // Biome colormap tint uv — computed once per quad on the CPU (worker thread)
  // so the fragment shader never evaluates any noise.
  float tintU = 0.5f, tintV = 0.5f;
  if (FoliageTint::isTintedLayer(textureLayerId)) {
    const float centerX = (p0x + p1x + p2x + p3x) * 0.25f;
    const float centerY = (p0y + p1y + p2y + p3y) * 0.25f;
    const float centerZ = (p0z + p1z + p2z + p3z) * 0.25f;
    FoliageTint::computeUV((int)std::floor(centerX), (int)std::floor(centerZ),
                           centerY, tintU, tintV);
  }

  float uvWidth = (float)quadWidth;
  float uvHeight = (float)quadHeight;
  float u0 = uvOffsetU, v0 = uvOffsetV;
  float u1 = uvOffsetU + uvWidth, v1 = uvOffsetV + uvHeight;
  
  float baseFaceLight = 1.0f;
  if (faceAxis == 1) {
    baseFaceLight = isBackFace ? 0.55f : 1.0f;
  } else if (faceAxis == 0) {
    baseFaceLight = 0.80f;
  } else {
    baseFaceLight = 0.70f;
  }

  float light = baseFaceLight; // Flat, clean lighting per face direction (No AO)

  if (faceAxis == 1) {
    if (!isBackFace) {
      pushVertex(vertexBuffer, p0x, p0y, p0z, u0, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p1x, p1y, p1z, u1, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, u1, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p0x, p0y, p0z, u0, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, u1, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p3x, p3y, p3z, u0, v0, textureLayerId, light, tintU, tintV, liquid);
    } else {
      pushVertex(vertexBuffer, p0x, p0y, p0z, u0, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p3x, p3y, p3z, u0, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, u1, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p0x, p0y, p0z, u0, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, u1, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p1x, p1y, p1z, u1, v1, textureLayerId, light, tintU, tintV, liquid);
    }
  } else if (faceAxis == 2) {
    if (!isBackFace) {
      pushVertex(vertexBuffer, p0x, p0y, p0z, u0, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p1x, p1y, p1z, u1, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, u1, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p0x, p0y, p0z, u0, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, u1, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p3x, p3y, p3z, u0, v1, textureLayerId, light, tintU, tintV, liquid);
    } else {
      pushVertex(vertexBuffer, p0x, p0y, p0z, u1, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p3x, p3y, p3z, u1, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, u0, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p0x, p0y, p0z, u1, v0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, u0, v1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p1x, p1y, p1z, u0, v0, textureLayerId, light, tintU, tintV, liquid);
    }
  } else {
    if (!isBackFace) {
      pushVertex(vertexBuffer, p0x, p0y, p0z, v0, u0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p1x, p1y, p1z, v0, u1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, v1, u1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p0x, p0y, p0z, v0, u0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, v1, u1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p3x, p3y, p3z, v1, u0, textureLayerId, light, tintU, tintV, liquid);
    } else {
      pushVertex(vertexBuffer, p0x, p0y, p0z, v0, u0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p3x, p3y, p3z, v1, u0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, v1, u1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p0x, p0y, p0z, v0, u0, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p2x, p2y, p2z, v1, u1, textureLayerId, light, tintU, tintV, liquid);
      pushVertex(vertexBuffer, p1x, p1y, p1z, v0, u1, textureLayerId, light, tintU, tintV, liquid);
    }
  }
}

// GreedyMesher::build — main entry point
void GreedyMesher::build(const Chunk &chunk, Chunk *neighborNX,
                         Chunk *neighborPX, Chunk *neighborNZ,
                         Chunk *neighborPZ, std::vector<float> &outVertices) {
  outVertices.clear();

  // Cross-chunk block query helper
  auto getBlockWithNeighbors = [&](int lx, int ly, int lz) -> BlockType {
    if (ly < 0 || ly >= Chunk::HEIGHT)
      return BlockType::Air;

    if (lx >= 0 && lx < Chunk::SIZE && lz >= 0 && lz < Chunk::SIZE)
      return chunk.getBlock(lx, ly, lz);

    if (lx < 0)
      return neighborNX ? neighborNX->getBlock(lx + Chunk::SIZE, ly, lz)
                        : BlockType::Air;
    if (lx >= Chunk::SIZE)
      return neighborPX ? neighborPX->getBlock(lx - Chunk::SIZE, ly, lz)
                        : BlockType::Air;

    if (lz < 0)
      return neighborNZ ? neighborNZ->getBlock(lx, ly, lz + Chunk::SIZE)
                        : BlockType::Air;
    if (lz >= Chunk::SIZE)
      return neighborPZ ? neighborPZ->getBlock(lx, ly, lz - Chunk::SIZE)
                        : BlockType::Air;

    return BlockType::Air;
  };

  auto getLiquidWithNeighbors = [&](int lx, int ly, int lz) -> LiquidType {
    if (ly < 0 || ly >= Chunk::HEIGHT)
      return LiquidType::None;

    if (lx >= 0 && lx < Chunk::SIZE && lz >= 0 && lz < Chunk::SIZE)
      return chunk.getLiquid(lx, ly, lz);

    if (lx < 0)
      return neighborNX ? neighborNX->getLiquid(lx + Chunk::SIZE, ly, lz)
                        : LiquidType::None;
    if (lx >= Chunk::SIZE)
      return neighborPX ? neighborPX->getLiquid(lx - Chunk::SIZE, ly, lz)
                        : LiquidType::None;

    if (lz < 0)
      return neighborNZ ? neighborNZ->getLiquid(lx, ly, lz + Chunk::SIZE)
                        : LiquidType::None;
    if (lz >= Chunk::SIZE)
      return neighborPZ ? neighborPZ->getLiquid(lx, ly, lz - Chunk::SIZE)
                        : LiquidType::None;

    return LiquidType::None;
  };

  auto getLiquidMassWithNeighbors = [&](int lx, int ly, int lz) -> uint8_t {
    if (ly < 0 || ly >= Chunk::HEIGHT)
      return 0;

    if (lx >= 0 && lx < Chunk::SIZE && lz >= 0 && lz < Chunk::SIZE)
      return chunk.liquids.getMass(lx, ly, lz);

    if (lx < 0)
      return neighborNX ? neighborNX->liquids.getMass(lx + Chunk::SIZE, ly, lz)
                        : 0;
    if (lx >= Chunk::SIZE)
      return neighborPX ? neighborPX->liquids.getMass(lx - Chunk::SIZE, ly, lz)
                        : 0;

    if (lz < 0)
      return neighborNZ ? neighborNZ->liquids.getMass(lx, ly, lz + Chunk::SIZE)
                        : 0;
    if (lz >= Chunk::SIZE)
      return neighborPZ ? neighborPZ->liquids.getMass(lx, ly, lz - Chunk::SIZE)
                        : 0;

    return 0;
  };

  int minLiquidY = Chunk::HEIGHT;
  int maxLiquidY = -1;
  auto accumulateLiquidBounds = [&](const Chunk *c) {
    if (!c || !c->liquids.hasAny())
      return;
    const int b = c->liquids.minY();
    const int t = c->liquids.maxY();
    if (b < minLiquidY) minLiquidY = b;
    if (t > maxLiquidY) maxLiquidY = t;
  };
  accumulateLiquidBounds(&chunk);
  accumulateLiquidBounds(neighborNX);
  accumulateLiquidBounds(neighborPX);
  accumulateLiquidBounds(neighborNZ);
  accumulateLiquidBounds(neighborPZ);
  const bool anyLiquid = (minLiquidY <= maxLiquidY);

  auto cellKind = [](BlockType blockType, LiquidType liquid) -> int {
    if (blockType != BlockType::Air)
      return 2; // solid
    if (liquid != LiquidType::None)
      return 1; // liquid
    return 0; // air
  };

  // A single 2D slice is at most SIZE * HEIGHT (128 KB instead of 2.1 MB on stack).
  static constexpr int kMaxSliceCells =
      (Chunk::SIZE * Chunk::HEIGHT > Chunk::SIZE * Chunk::SIZE)
          ? (Chunk::SIZE * Chunk::HEIGHT)
          : (Chunk::SIZE * Chunk::SIZE);
  FaceMaskCell faceMask[kMaxSliceCells];
  int chunkDimensions[3] = {Chunk::SIZE, Chunk::HEIGHT, Chunk::SIZE};
  int currentPos[3];
  int stepAlongAxis[3];

  for (int faceAxis = 0; faceAxis < 3; faceAxis++) {
    int uAxis = (faceAxis + 1) % 3;
    int vAxis = (faceAxis + 2) % 3;

    stepAlongAxis[0] = stepAlongAxis[1] = stepAlongAxis[2] = 0;
    stepAlongAxis[faceAxis] = 1;

    for (currentPos[faceAxis] = -1;
         currentPos[faceAxis] < chunkDimensions[faceAxis];
         currentPos[faceAxis]++) {
      int maskIndex = 0;
      for (currentPos[vAxis] = 0; currentPos[vAxis] < chunkDimensions[vAxis];
           currentPos[vAxis]++)
        for (currentPos[uAxis] = 0; currentPos[uAxis] < chunkDimensions[uAxis];
             currentPos[uAxis]++) {
          BlockType blockA = getBlockWithNeighbors(currentPos[0], currentPos[1],
                                                   currentPos[2]);
          BlockType blockB =
              getBlockWithNeighbors(currentPos[0] + stepAlongAxis[0],
                                    currentPos[1] + stepAlongAxis[1],
                                    currentPos[2] + stepAlongAxis[2]);

          const int ay = currentPos[1];
          const int by = currentPos[1] + stepAlongAxis[1];
          LiquidType liquidA = (anyLiquid && blockA == BlockType::Air &&
                                ay >= minLiquidY && ay <= maxLiquidY)
              ? getLiquidWithNeighbors(currentPos[0], ay, currentPos[2])
              : LiquidType::None;
          LiquidType liquidB = (anyLiquid && blockB == BlockType::Air &&
                                by >= minLiquidY && by <= maxLiquidY)
              ? getLiquidWithNeighbors(currentPos[0] + stepAlongAxis[0], by,
                                        currentPos[2] + stepAlongAxis[2])
              : LiquidType::None;

          const int kindA = cellKind(blockA, liquidA);
          const int kindB = cellKind(blockB, liquidB);

          uint8_t tierA = 8;
          uint8_t tierB = 8;
          if (kindA == 1) {
            const uint8_t mA = getLiquidMassWithNeighbors(currentPos[0], ay, currentPos[2]);
            tierA = static_cast<uint8_t>(std::clamp((mA + 1) / 2, 1, 8));
          }
          if (kindB == 1) {
            const uint8_t mB = getLiquidMassWithNeighbors(
                currentPos[0] + stepAlongAxis[0], by,
                currentPos[2] + stepAlongAxis[2]);
            tierB = static_cast<uint8_t>(std::clamp((mB + 1) / 2, 1, 8));
          }

          // Emit a face when:
          // - solid/liquid/air boundary changes
          // - two different liquid species meet
          // - two side-by-side cells of the same liquid have different heights (waterfall/step side texture!)
          const bool liquidHeightStep =
              (faceAxis != 1 && kindA == 1 && kindB == 1 && liquidA == liquidB && tierA != tierB);

          if (kindA != kindB || (kindA == 1 && liquidA != liquidB) || liquidHeightStep) {
            const bool ownerIsA = liquidHeightStep
                ? (tierA > tierB)
                : ((kindA > kindB) ||
                   (kindA == 1 && kindB == 1 &&
                    static_cast<uint8_t>(liquidA) > static_cast<uint8_t>(liquidB)));
            int ownerKind = ownerIsA ? kindA : kindB;
            bool ownerBack = !ownerIsA;
            int ownerLayer;
            BlockType ownerBlock = BlockType::Air;
            LiquidType ownerLiquid = LiquidType::None;
            bool lowerTop = false;
            uint8_t ownerVolTier = 8;
            if (ownerKind == 2) {
              ownerBlock = ownerIsA ? blockA : blockB;
              ownerLayer = getTextureLayerForFace(ownerBlock, faceAxis, ownerBack);
            } else {
              ownerLiquid = ownerIsA ? liquidA : liquidB;
              ownerLayer = LiquidProperties::get(ownerLiquid).textureLayer;
              const int ox = currentPos[0] + (ownerIsA ? 0 : stepAlongAxis[0]);
              const int oy = currentPos[1] + (ownerIsA ? 0 : stepAlongAxis[1]);
              const int oz = currentPos[2] + (ownerIsA ? 0 : stepAlongAxis[2]);
              ownerVolTier = ownerIsA ? tierA : tierB;
              if (faceAxis != 1) {
                lowerTop = (getBlockWithNeighbors(ox, oy + 1, oz) == BlockType::Air &&
                            getLiquidWithNeighbors(ox, oy + 1, oz) != ownerLiquid);
              }
            }
            faceMask[maskIndex++] = {ownerBlock, ownerBack, ownerLayer, ownerLiquid, lowerTop, ownerVolTier};
          } else {
            faceMask[maskIndex++] = {BlockType::Air, false, -1, LiquidType::None, false, 8};
          }
        }

      currentPos[faceAxis]++;

      auto getMaskIndex = [&](int uPos, int vPos) {
        return uPos + vPos * chunkDimensions[uAxis];
      };

      for (int vPos = 0; vPos < chunkDimensions[vAxis]; vPos++)
        for (int uPos = 0; uPos < chunkDimensions[uAxis];) {
          FaceMaskCell currentCell = faceMask[getMaskIndex(uPos, vPos)];
          if (currentCell.blockType == BlockType::Air &&
              currentCell.liquid == LiquidType::None) {
            uPos++;
            continue;
          }

          // Expand right
          int mergedWidth = 1;
          while (uPos + mergedWidth < chunkDimensions[uAxis]) {
            FaceMaskCell &neighbor =
                faceMask[getMaskIndex(uPos + mergedWidth, vPos)];
            if (neighbor.blockType != currentCell.blockType ||
                neighbor.isBackFace != currentCell.isBackFace ||
                neighbor.textureLayerId != currentCell.textureLayerId ||
                neighbor.liquid != currentCell.liquid ||
                neighbor.lowerTopEdge != currentCell.lowerTopEdge ||
                neighbor.volumeTier != currentCell.volumeTier)
              break;
            mergedWidth++;
          }

          // Expand down
          int mergedHeight = 1;
          bool canExpandDown = false;
          while (vPos + mergedHeight < chunkDimensions[vAxis] &&
                 !canExpandDown) {
            for (int col = 0; col < mergedWidth; col++) {
              FaceMaskCell &neighbor =
                  faceMask[getMaskIndex(uPos + col, vPos + mergedHeight)];
              if (neighbor.blockType != currentCell.blockType ||
                  neighbor.isBackFace != currentCell.isBackFace ||
                  neighbor.textureLayerId != currentCell.textureLayerId ||
                  neighbor.liquid != currentCell.liquid ||
                  neighbor.lowerTopEdge != currentCell.lowerTopEdge ||
                  neighbor.volumeTier != currentCell.volumeTier) {
                canExpandDown = true;
                break;
              }
            }
            if (!canExpandDown)
              mergedHeight++;
          }

          int duStep[3] = {0, 0, 0};
          int dvStep[3] = {0, 0, 0};
          duStep[uAxis] = mergedWidth;
          dvStep[vAxis] = mergedHeight;

          int quadOrigin[3] = {0, 0, 0};
          quadOrigin[faceAxis] = currentPos[faceAxis];
          quadOrigin[uAxis] = uPos;
          quadOrigin[vAxis] = vPos;

          float corner0x = (float)quadOrigin[0];
          float corner0y = (float)quadOrigin[1];
          float corner0z = (float)quadOrigin[2];
          float corner1x = corner0x + duStep[0];
          float corner1y = corner0y + duStep[1];
          float corner1z = corner0z + duStep[2];
          float corner2x = corner1x + dvStep[0];
          float corner2y = corner1y + dvStep[1];
          float corner2z = corner1z + dvStep[2];
          float corner3x = corner0x + dvStep[0];
          float corner3y = corner0y + dvStep[1];
          float corner3z = corner0z + dvStep[2];

          // Pull liquid top faces and exposed top edges of liquid side faces
          // down based on actual continuous volume so shallow streams & draining
          // lakes smoothly lower instead of staying locked to block height.
          if (currentCell.liquid != LiquidType::None) {
            const float vol = static_cast<float>(currentCell.volumeTier) / 8.0f;
            const float offset = LiquidRenderer::surfaceYOffset(currentCell.liquid, vol);
            if (faceAxis == 1 && !currentCell.isBackFace) {
              corner0y -= offset;
              corner1y -= offset;
              corner2y -= offset;
              corner3y -= offset;
            } else if (faceAxis != 1 && currentCell.lowerTopEdge) {
              const float topY = std::max(std::max(corner0y, corner1y),
                                          std::max(corner2y, corner3y));
              if (corner0y == topY) corner0y -= offset;
              if (corner1y == topY) corner1y -= offset;
              if (corner2y == topY) corner2y -= offset;
              if (corner3y == topY) corner3y -= offset;
            }
          }

          float chunkOffsetX = (float)(chunk.chunkX * Chunk::SIZE);
          float chunkOffsetZ = (float)(chunk.chunkZ * Chunk::SIZE);

          corner0x += chunkOffsetX;
          corner1x += chunkOffsetX;
          corner2x += chunkOffsetX;
          corner3x += chunkOffsetX;

          corner0z += chunkOffsetZ;
          corner1z += chunkOffsetZ;
          corner2z += chunkOffsetZ;
          corner3z += chunkOffsetZ;

          int worldU =
              quadOrigin[uAxis] +
              (uAxis == 0 ? chunk.chunkX * Chunk::SIZE
                          : (uAxis == 2 ? chunk.chunkZ * Chunk::SIZE : 0));
          int worldV =
              quadOrigin[vAxis] +
              (vAxis == 0 ? chunk.chunkX * Chunk::SIZE
                          : (vAxis == 2 ? chunk.chunkZ * Chunk::SIZE : 0));

          emitQuad(outVertices, corner0x, corner0y, corner0z, corner1x,
                   corner1y, corner1z, corner2x, corner2y, corner2z, corner3x,
                   corner3y, corner3z, faceAxis, currentCell.isBackFace,
                   mergedWidth, mergedHeight, currentCell.textureLayerId,
                   worldU, worldV,
                   currentCell.liquid == LiquidType::None
                       ? 0.0f : static_cast<float>(currentCell.liquid));

          for (int v = 0; v < mergedHeight; v++) {
            for (int u = 0; u < mergedWidth; u++) {
              faceMask[getMaskIndex(uPos + u, vPos + v)] = {BlockType::Air,
                                                            false, -1, LiquidType::None, false, 16};
            }
          }

          uPos += mergedWidth;
        }

      currentPos[faceAxis]--;
    }
  }
}