#pragma once

#include "../renderer/opengl/Mesh.h"
#include "block/BlockType.h"
#include "liquid/LiquidType.h"
#include "liquid/LiquidStorage.h"
#include <glm/glm.hpp>
#include "../core/Setting.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class World;
class GreedyMesher;

class Chunk {
public:
  static constexpr int SIZE = 16;
  static constexpr int HEIGHT = Setting::worldHeight;

  int heightMap[SIZE][SIZE];

  int chunkX;
  int chunkZ;

  bool dirty = false;
  std::atomic<bool> empty = true;

  // std::mutex meshMutex;

  World *world;

  Chunk *leftChunk = nullptr;
  Chunk *rightChunk = nullptr;
  Chunk *frontChunk = nullptr;
  Chunk *backChunk = nullptr;

  BlockType blocks[SIZE][HEIGHT][SIZE];
  LiquidStorage liquids;

  std::unique_ptr<Mesh> mesh;       // opaque geometry
  std::unique_ptr<Mesh> liquidMesh; // transparent liquids (drawn after all opaque)

  glm::vec3 getMinBounds() const;
  glm::vec3 getMaxBounds() const;

  std::vector<float> vertices;
  std::vector<float> pendingVertices;   

  bool meshReady = false;  

  // Time in seconds when the mesh was first uploaded to GPU for spawn animation effects
  float spawnTime = -1.0f;

  Chunk(int x, int z, World *world);

  void generateMeshData();
  void uploadMesh();

  void draw();       // draws opaque geometry
  void drawLiquid(); // draws liquid geometry

  inline LiquidType getLiquid(int x, int y, int z) const {
    return liquids.get(x, y, z);
  }

  inline void setLiquid(int x, int y, int z, LiquidType type) {
    liquids.set(x, y, z, type);
  }

  // Mark a cell as a permanent, terrain-placed source that LiquidDynamics
  // will never drain.  Called by TerrainGenerator instead of setLiquid.
  inline void setLiquidSource(int x, int y, int z, LiquidType type) {
    liquids.setSource(x, y, z, type);
  }

  inline bool isLiquidSource(int x, int y, int z) const {
    return liquids.isSource(x, y, z);
  }

  inline void fillLiquid(int x, int z, int bottomY, int topY, LiquidType type,
                         bool markSource = false) {
    liquids.fillRun(x, z, bottomY, topY, type, markSource);
  }

  // Remove liquid runs that overlap non-solid cells (e.g. a stem/terrain
  // block was written on top of a generated liquid cell).
  void sanitizeLiquids();

  inline BlockType getBlock(int x, int y, int z) const {
    if (x < 0 || x >= SIZE || y < 0 || y >= HEIGHT || z < 0 || z >= SIZE)
      return BlockType::Air;

    return blocks[x][y][z];
  }

  friend class GreedyMesher;

private:
  void addFace(const float *face, int count, float wx, float wy, float wz,
               int tileIndex);
};