#pragma once

#include <glad/gl.h>
#include <glm/glm.hpp>

#include <memory>

class Shader;

// Single low-resolution directional shadow map.
// Rendered depth-only for nearby terrain chunks + the player, then sampled with
// a small PCF kernel by the terrain and player shaders. No cascades, no shadow
// textures, and only chunks inside the small shadow radius are drawn.
class ShadowMap
{
public:
    ShadowMap();
    ~ShadowMap();

    ShadowMap(const ShadowMap &) = delete;
    ShadowMap &operator=(const ShadowMap &) = delete;

    void init();

    // Binds the depth FBO and prepares the depth-only shader for this frame.
    void begin(const glm::vec3 &lightDir, const glm::vec3 &focus);
    void end();

    GLuint getTexture() const { return depthTexture; }
    const glm::mat4 &getLightSpaceMatrix() const { return lightSpaceMatrix; }

    // Uniform helpers used while filling the shadow map.
    void setTime(float timeSeconds);
    void setAnimateChunk(bool animate);
    void setChunkSpawnTime(float spawnTime);
    void setModelMatrix(const glm::mat4 &model);

private:
    std::unique_ptr<Shader> shader;
    GLuint fbo = 0;
    GLuint depthTexture = 0;
    int resolution = 1024;
    glm::mat4 lightSpaceMatrix{1.0f};

    GLint uLightSpaceMatrix = -1;
    GLint uModel = -1;
    GLint uTime = -1;
    GLint uChunkSpawnTime = -1;
    GLint uAnimateChunk = -1;

    bool active = false;

    // OpenGL state saved while the shadow FBO is bound.
    GLint savedViewport[4] = {0, 0, 0, 0};
    GLboolean savedColorMask[4] = {GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE};
    GLboolean savedDepthMask = GL_TRUE;
    GLboolean savedDepthTest = GL_TRUE;
    GLboolean savedBlend = GL_FALSE;
    GLboolean savedCull = GL_FALSE;
    GLboolean savedPolygonOffset = GL_FALSE;
    GLint savedCullFace = GL_BACK;
    GLint savedFrontFace = GL_CCW;
    GLint savedDepthFunc = GL_LESS;
    GLfloat savedClearDepth = 1.0f;
};
