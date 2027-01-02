#pragma once

#include <SDL3/SDL.h>

#include "../camera/Camera.h"
#include "../core/Setting.h"

#include "../ecs/components/RigidBody.h"
#include "../ecs/components/Transform.h"
class Time;
class World;

class PlayerController {
public:
  void update(Camera &camera, TransformComponent &transform,
              RigidbodyComponent &rigidbody, bool &cursorLocked,
              SDL_Window *window, Time &time, World &world, float dt);

public:
  bool debugVisible = false;
  
private:
  void raycast(Camera &camera, World &world, bool place);

private:
  float reach = Setting::reachDistance;

  int breakCooldown = Setting::breakCooldown;
  int placeCooldown = Setting::placeCooldown;

  bool bHeld = false;

  // Sprint-swim (Minecraft-like): hold Ctrl+W or double-tap W while in water.
  float wDoubleTapTimer = 0.0f;
  bool wDoubleTapSprint = false;

  int lastBreakTick = 0;
  int lastPlaceTick = 0;
};