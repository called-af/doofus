#pragma once

#include "opengl/Shader.h"
#include <glad/gl.h>
#include <glm/glm.hpp>

// Everything the sky dome needs for one frame: the day/night palette, the
// sun/moon discs, and the active light + camera for the cloud layer.
struct SkyParams {
  glm::vec3 topColor{0.0f};
  glm::vec3 horizonColor{0.0f};
  glm::vec3 bottomColor{0.0f};
  glm::vec3 sunDir{0.0f, 1.0f, 0.0f};
  glm::vec3 moonDir{0.0f, -1.0f, 0.0f};

  glm::vec3 lightDir{0.0f, 1.0f, 0.0f};
  glm::vec3 lightColor{0.0f};
  glm::vec3 ambientColor{0.0f};

  glm::vec3 cameraPos{0.0f};
  float time = 0.0f;
  float cloudCoverage = 0.0f;
  float cloudHeight = 420.0f;
  // World-space render distance (blocks) used to scale cloud detail + fade.
  float renderDistance = 192.0f;
};

class Sky {
public:
  Sky();
  ~Sky();

  void Init();

  void Render(const SkyParams &params);

public:
  GLuint VAO = 0;
  GLuint VBO = 0;
  Shader *shader = nullptr;

  void setupMesh();

private:
  // Cached uniform locations (queried once at Init).
  GLint locTopColor = -1;
  GLint locHorizonColor = -1;
  GLint locBottomColor = -1;
  GLint locSunDir = -1;
  GLint locMoonDir = -1;
  GLint locCameraPos = -1;
  GLint locTime = -1;
  GLint locLightDir = -1;
  GLint locLightColor = -1;
  GLint locAmbientColor = -1;
  GLint locCloudCoverage = -1;
  GLint locCloudHeight = -1;
  GLint locRenderDistance = -1;
};
