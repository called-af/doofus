#version 460 core

layout(location = 0) in vec3 aPos;

uniform mat4 uModel;
uniform mat4 uLightSpaceMatrix;

uniform int   uAnimateChunk;
uniform float uTime;
uniform float uChunkSpawnTime;

void main()
{
    vec3 pos = aPos;

    // Keep chunk shadow casters in sync with the visible chunk rise animation.
    if (uAnimateChunk != 0 && uChunkSpawnTime >= 0.0) {
        float elapsed  = uTime - uChunkSpawnTime;
        float duration = 0.5;
        float rise     = 8.0;
        float t        = clamp(elapsed / duration, 0.0, 1.0);
        float ease     = t * t * (3.0 - 2.0 * t);
        pos.y += mix(-rise, 0.0, ease);
    }

    vec4 worldPos = uModel * vec4(pos, 1.0);
    gl_Position = uLightSpaceMatrix * worldPos;
}
