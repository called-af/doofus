#include "PhysicsSystem.h"
#include "../../world/liquid/WaterGameplay.h"
#include <cmath>

bool PhysicsSystem::checkCollision(float x, float y, float z, World &world) {
  float size = 0.3f;

  for (float ix = -size; ix <= size; ix += size)
    for (float iy = 0; iy <= 1.8f; iy += 0.9f)
      for (float iz = -size; iz <= size; iz += size) {
        if (world.isSolid((int)floor(x + ix), (int)floor(y + iy),
                          (int)floor(z + iz))) {
          return true;
        }
      }

  return false;
}

void PhysicsSystem::update(TransformComponent &transform,
                           RigidbodyComponent &rigidbody, World &world,
                           float dt) {
  // Detect if player/body is inside liquid to apply swim physics instead of full fall gravity.
  const int bx = (int)floor(transform.position.x);
  const int bz = (int)floor(transform.position.z);
  bool anyBodyInLiquid =
      world.getLiquidVolume(bx, (int)floor(transform.position.y + 0.15f), bz) > 0.12f ||
      world.getLiquidVolume(bx, (int)floor(transform.position.y + 0.90f), bz) > 0.12f ||
      world.getLiquidVolume(bx, (int)floor(transform.position.y + 1.50f), bz) > 0.12f;

  // Same rule as the player controller: a single block of water is not a
  // swim zone; only columns with more than one block of water do buoyancy.
  int minSampleY = std::min({(int)floor(transform.position.y + 0.15f),
                              (int)floor(transform.position.y + 0.90f),
                              (int)floor(transform.position.y + 1.50f)});
  int waterDepth = anyBodyInLiquid ? world.getLiquidDepthAt(bx, bz, minSampleY) : 0;
  const LiquidType probeType = anyBodyInLiquid
      ? world.getLiquid(bx, minSampleY, bz) : LiquidType::None;
  bool inLiquid = anyBodyInLiquid && waterDepth > 1 && probeType == LiquidType::Water;

  if (!inLiquid) {
    // Normal land gravity
    rigidbody.velocity.y += rigidbody.gravity * dt;
  } else {
    // Light buoyancy & drag so swimming controls feel responsive
    const BuoyancySample buoyancy = WaterBuoyancy::applyToBody(
        world, transform.position, 0.3f, 1.8f, rigidbody.velocity, 1.05f, dt * 0.25f);
    (void)buoyancy;
  }

  glm::vec3 pos = transform.position;

  glm::vec3 next = pos;

  // =========================
  // X axis
  // =========================
  next.x = pos.x + rigidbody.velocity.x * dt;

  if (checkCollision(next.x, pos.y, pos.z, world)) {
    rigidbody.velocity.x = 0.0f;
    next.x = pos.x;
  }

  // =========================
  // Z axis
  // =========================
  next.z = pos.z + rigidbody.velocity.z * dt;

  if (checkCollision(next.x, pos.y, next.z, world)) {
    rigidbody.velocity.z = 0.0f;
    next.z = pos.z;
  }

  // =========================
  // Y axis
  // =========================
  next.y = pos.y + rigidbody.velocity.y * dt;

  bool hitY = checkCollision(next.x, next.y, next.z, world);

  if (hitY) {
    if (rigidbody.velocity.y < 0.0f) {
      rigidbody.grounded = true;
    }

    rigidbody.velocity.y = 0.0f;
    next.y = pos.y;
  } else {
    rigidbody.grounded = false;
  }

  // apply final position
  transform.position = next;

  // friction (ground movement feel)
  rigidbody.velocity.x *= 0.82f;
  rigidbody.velocity.z *= 0.82f;
}