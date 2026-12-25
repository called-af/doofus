#include "Sky.h"

static float skyVertices[] = {-1.0f, -1.0f, 1.0f, -1.0f, -1.0f, 1.0f,

                              -1.0f, 1.0f,  1.0f, -1.0f, 1.0f,  1.0f};

Sky::Sky() {}

Sky::~Sky() {
  glDeleteVertexArrays(1, &VAO);
  glDeleteBuffers(1, &VBO);
  delete shader;
}

void Sky::Init() {
  shader = new Shader("assets/shaders/sky.vert", "assets/shaders/sky.frag");

  locTopColor = glGetUniformLocation(shader->id, "uTopColor");
  locHorizonColor = glGetUniformLocation(shader->id, "uHorizonColor");
  locBottomColor = glGetUniformLocation(shader->id, "uBottomColor");
  locSunDir = glGetUniformLocation(shader->id, "uSunDir");
  locMoonDir = glGetUniformLocation(shader->id, "uMoonDir");
  locCameraPos = glGetUniformLocation(shader->id, "uCameraPos");
  locTime = glGetUniformLocation(shader->id, "uTime");
  locLightDir = glGetUniformLocation(shader->id, "uLightDir");
  locLightColor = glGetUniformLocation(shader->id, "uLightColor");
  locAmbientColor = glGetUniformLocation(shader->id, "uAmbientColor");
  locCloudCoverage = glGetUniformLocation(shader->id, "uCloudCoverage");
  locCloudHeight = glGetUniformLocation(shader->id, "uCloudHeight");
  locRenderDistance = glGetUniformLocation(shader->id, "uRenderDistance");

  setupMesh();
}

void Sky::setupMesh() {
  glGenVertexArrays(1, &VAO);
  glGenBuffers(1, &VBO);

  glBindVertexArray(VAO);

  glBindBuffer(GL_ARRAY_BUFFER, VBO);
  glBufferData(GL_ARRAY_BUFFER, sizeof(skyVertices), skyVertices,
               GL_STATIC_DRAW);

  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void *)0);
  glEnableVertexAttribArray(0);

  glBindVertexArray(0);
}

void Sky::Render(const SkyParams &p) {
  // Sky quad sits at the far plane. Depth test rejects all pixels already
  // covered by opaque terrain/player, so the cloud shader only runs on actual
  // sky pixels instead of shading the whole screen and being overdrawn.
  glDepthMask(GL_FALSE);
  glEnable(GL_DEPTH_TEST);
  glDepthFunc(GL_LEQUAL);

  shader->use();

  glUniform3f(locTopColor, p.topColor.r, p.topColor.g, p.topColor.b);
  glUniform3f(locHorizonColor, p.horizonColor.r, p.horizonColor.g,
              p.horizonColor.b);
  glUniform3f(locBottomColor, p.bottomColor.r, p.bottomColor.g,
              p.bottomColor.b);
  glUniform3f(locSunDir, p.sunDir.x, p.sunDir.y, p.sunDir.z);
  glUniform3f(locMoonDir, p.moonDir.x, p.moonDir.y, p.moonDir.z);

  glUniform3f(locCameraPos, p.cameraPos.x, p.cameraPos.y, p.cameraPos.z);
  glUniform1f(locTime, p.time);
  glUniform3f(locLightDir, p.lightDir.x, p.lightDir.y, p.lightDir.z);
  glUniform3f(locLightColor, p.lightColor.r, p.lightColor.g, p.lightColor.b);
  glUniform3f(locAmbientColor, p.ambientColor.r, p.ambientColor.g,
              p.ambientColor.b);
  glUniform1f(locCloudCoverage, p.cloudCoverage);
  glUniform1f(locCloudHeight, p.cloudHeight);
  glUniform1f(locRenderDistance, p.renderDistance);

  glBindVertexArray(VAO);
  glDrawArrays(GL_TRIANGLES, 0, 6);

  glDepthFunc(GL_LESS);
  glDepthMask(GL_TRUE);
}
