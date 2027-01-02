#include "Chunk.h"
#include "World.h"
#include "mesher/GreedyMesher.h"
#include "mesher/LiquidMeshSplit.h"
#include <cstring>
#include <glm/glm.hpp>
#include <iostream>
#include <SDL3/SDL.h>

Chunk::Chunk(int x, int z, World *worldPtr) {
  chunkX = x;
  chunkZ = z;
  world = worldPtr;
}


void Chunk::sanitizeLiquids() {
    if (!liquids.hasAny())
        return;
    for (int x = 0; x < SIZE; ++x) {
        for (int z = 0; z < SIZE; ++z) {
            const LiquidStorage::Column col = liquids.column(x, z);
            for (int i = 0; i < col.runCount; ++i) {
                const LiquidStorage::Run &r = col.runs[i];
                for (int y = r.bottomY; y <= r.topY; ++y) {
                    if (getBlock(x, y, z) != BlockType::Air)
                        setLiquid(x, y, z, LiquidType::None);
                }
            }
        }
    }
}
void Chunk::generateMeshData() {
    vertices.clear();
    pendingVertices.clear();

    Chunk *neighborNX = world->getChunk(chunkX - 1, chunkZ);
    Chunk *neighborPX = world->getChunk(chunkX + 1, chunkZ);
    Chunk *neighborNZ = world->getChunk(chunkX, chunkZ - 1);
    Chunk *neighborPZ = world->getChunk(chunkX, chunkZ + 1);

    GreedyMesher::build(*this, neighborNX, neighborPX, neighborNZ, neighborPZ, vertices);

    pendingVertices = std::move(vertices);
}

void Chunk::uploadMesh() {
    std::vector<float> opaqueVertices;
    std::vector<float> liquidVertices;
    LiquidMeshSplit::splitUnindexed(pendingVertices, opaqueVertices, liquidVertices);

    empty.store(opaqueVertices.empty() && liquidVertices.empty());

    auto uploadPart = [&](std::unique_ptr<Mesh> &slot, std::vector<float> &verts) {
        if (verts.empty()) {
            slot.reset();
            return;
        }
        const unsigned int size = verts.size() * sizeof(float);
        if (!slot) {
            slot = std::make_unique<Mesh>(verts.data(), size);
            // Record spawn time only when geometry is first created
            if (spawnTime < 0.0f)
                spawnTime = (float)(SDL_GetTicks() / 1000.0);
        } else {
            slot->update(verts.data(), size);
        }
    };
    uploadPart(mesh, opaqueVertices);
    uploadPart(liquidMesh, liquidVertices);

    pendingVertices.clear();
}

void Chunk::draw() {
  if (mesh)
    mesh->draw();
}

void Chunk::drawLiquid() {
  if (liquidMesh)
    liquidMesh->draw();
}

glm::vec3 Chunk::getMinBounds() const {
  return glm::vec3(chunkX * SIZE, 0, chunkZ * SIZE);
}

glm::vec3 Chunk::getMaxBounds() const {
  return glm::vec3(chunkX * SIZE + SIZE, HEIGHT, chunkZ * SIZE + SIZE);
}
