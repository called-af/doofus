#include "ShadowMap.h"

#include "../core/Setting.h"
#include "opengl/Shader.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>

ShadowMap::ShadowMap() = default;

ShadowMap::~ShadowMap()
{
    if (fbo)
        glDeleteFramebuffers(1, &fbo);
    if (depthTexture)
        glDeleteTextures(1, &depthTexture);
}

void ShadowMap::init()
{
    resolution = std::clamp(Setting::shadowMapResolution, 256, 2048);

    shader = std::make_unique<Shader>("assets/shaders/shadow_depth.vert",
                                      "assets/shaders/shadow_depth.frag");
    uLightSpaceMatrix = glGetUniformLocation(shader->id, "uLightSpaceMatrix");
    uModel = glGetUniformLocation(shader->id, "uModel");
    uTime = glGetUniformLocation(shader->id, "uTime");
    uChunkSpawnTime = glGetUniformLocation(shader->id, "uChunkSpawnTime");
    uAnimateChunk = glGetUniformLocation(shader->id, "uAnimateChunk");

    glGenTextures(1, &depthTexture);
    glBindTexture(GL_TEXTURE_2D, depthTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24,
                 resolution, resolution, 0, GL_DEPTH_COMPONENT,
                 GL_FLOAT, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    const float border[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT,
                           GL_TEXTURE_2D, depthTexture, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);

    const GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE)
        std::cerr << "[ShadowMap] Incomplete framebuffer: 0x"
                  << std::hex << status << std::dec << "\n";

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void ShadowMap::begin(const glm::vec3 &lightDir, const glm::vec3 &focus)
{
    if (!shader || !fbo)
        return;

    glm::vec3 dir = lightDir;
    const float dirLen = glm::length(dir);
    if (dirLen < 1e-5f)
        dir = glm::vec3(0.0f, 1.0f, 0.0f);
    else
        dir /= dirLen;

    // Light view basis. The sun/moon orbit in the XY plane, so keep a stable
    // up vector and switch only when the light is nearly straight overhead.
    const glm::vec3 up = (std::abs(dir.y) > 0.95f)
                             ? glm::vec3(0.0f, 0.0f, 1.0f)
                             : glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 forward = -dir;
    glm::vec3 right = glm::cross(forward, up);
    const float rightLen = glm::length(right);
    right = (rightLen > 1e-5f) ? right / rightLen : glm::vec3(1.0f, 0.0f, 0.0f);
    const glm::vec3 camUp = glm::normalize(glm::cross(right, forward));

    const float radius = std::max(Setting::shadowRadius, 16.0f);
    const float depthExtent = std::max(Setting::shadowDepthExtent, radius * 2.0f);

    // Snap the focus to shadow texel increments to stop shadow shimmering
    // while moving the camera/player.
    const float texelWorld = (2.0f * radius) / static_cast<float>(resolution);
    const float sx = std::floor(glm::dot(focus, right) / texelWorld) * texelWorld;
    const float sy = std::floor(glm::dot(focus, camUp) / texelWorld) * texelWorld;
    const float sz = glm::dot(focus, dir);
    const glm::vec3 snappedFocus = right * sx + camUp * sy + dir * sz;

    const glm::vec3 eye = snappedFocus + dir * depthExtent;
    const glm::mat4 lightView = glm::lookAt(eye, snappedFocus, up);
    const glm::mat4 lightProj = glm::ortho(-radius, radius, -radius, radius,
                                           1.0f, depthExtent * 2.0f);
    lightSpaceMatrix = lightProj * lightView;

    // Save the small amount of GL state the depth pass changes.
    glGetIntegerv(GL_VIEWPORT, savedViewport);
    glGetBooleanv(GL_COLOR_WRITEMASK, savedColorMask);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &savedDepthMask);
    savedDepthTest = glIsEnabled(GL_DEPTH_TEST);
    savedBlend = glIsEnabled(GL_BLEND);
    savedCull = glIsEnabled(GL_CULL_FACE);
    savedPolygonOffset = glIsEnabled(GL_POLYGON_OFFSET_FILL);
    glGetIntegerv(GL_CULL_FACE_MODE, &savedCullFace);
    glGetIntegerv(GL_FRONT_FACE, &savedFrontFace);
    glGetIntegerv(GL_DEPTH_FUNC, &savedDepthFunc);
    glGetFloatv(GL_DEPTH_CLEAR_VALUE, &savedClearDepth);

    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, resolution, resolution);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_TRUE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LESS);
    glDisable(GL_BLEND);
    glEnable(GL_CULL_FACE);
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(1.5f, 3.0f);
    glClearDepth(1.0);
    glClear(GL_DEPTH_BUFFER_BIT);

    shader->use();
    glUniformMatrix4fv(uLightSpaceMatrix, 1, GL_FALSE,
                       glm::value_ptr(lightSpaceMatrix));
    const glm::mat4 identity(1.0f);
    glUniformMatrix4fv(uModel, 1, GL_FALSE, glm::value_ptr(identity));
    glUniform1f(uTime, 0.0f);
    glUniform1i(uAnimateChunk, 0);
    glUniform1f(uChunkSpawnTime, -1.0f);

    active = true;
}

void ShadowMap::end()
{
    if (!active)
        return;

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(savedViewport[0], savedViewport[1],
               savedViewport[2], savedViewport[3]);
    glColorMask(savedColorMask[0], savedColorMask[1],
                savedColorMask[2], savedColorMask[3]);
    glDepthMask(savedDepthMask);
    if (savedDepthTest)
        glEnable(GL_DEPTH_TEST);
    else
        glDisable(GL_DEPTH_TEST);
    if (savedBlend)
        glEnable(GL_BLEND);
    else
        glDisable(GL_BLEND);
    if (savedCull)
        glEnable(GL_CULL_FACE);
    else
        glDisable(GL_CULL_FACE);
    if (savedPolygonOffset)
        glEnable(GL_POLYGON_OFFSET_FILL);
    else
        glDisable(GL_POLYGON_OFFSET_FILL);
    glCullFace(savedCullFace);
    glFrontFace(savedFrontFace);
    glDepthFunc(savedDepthFunc);
    glClearDepth(savedClearDepth);

    active = false;
}

void ShadowMap::setTime(float timeSeconds)
{
    if (shader && active)
        glUniform1f(uTime, timeSeconds);
}

void ShadowMap::setAnimateChunk(bool animate)
{
    if (shader && active)
        glUniform1i(uAnimateChunk, animate ? 1 : 0);
}

void ShadowMap::setChunkSpawnTime(float spawnTime)
{
    if (shader && active)
        glUniform1f(uChunkSpawnTime, spawnTime);
}

void ShadowMap::setModelMatrix(const glm::mat4 &model)
{
    if (shader && active)
        glUniformMatrix4fv(uModel, 1, GL_FALSE, glm::value_ptr(model));
}
