#version 330 core

#include "common/sky.glsl"
#include "common/clouds.glsl"

in vec3 viewRay;
out vec4 FragColor;

uniform mat4 invProj;
uniform mat4 invView;

uniform vec3 uTopColor;
uniform vec3 uHorizonColor;
uniform vec3 uBottomColor;
uniform vec3 uSunDir;
uniform vec3 uMoonDir;

// Cloud layer + the active sun/moon light used to shade it
uniform vec3  uCameraPos;
uniform float uTime;
uniform vec3  uLightDir;
uniform vec3  uLightColor;
uniform vec3  uAmbientColor;
uniform float uCloudCoverage;
uniform float uCloudHeight;
uniform float uRenderDistance; // world-space render distance (blocks)

void main()
{
    vec4 ray = invProj * vec4(viewRay, 1.0);
    ray = vec4(ray.xyz, 0.0);

    vec3 worldDir = normalize((invView * ray).xyz);

    vec3 sky = skyGradient(worldDir, uTopColor, uHorizonColor, uBottomColor);

    // Sun disc and glow
    float sunDist = distance(worldDir, normalize(uSunDir));
    float sunDisc = smoothstep(0.05, 0.02, sunDist);
    float sunGlow = exp(-sunDist * sunDist * 50.0) * 0.6;

    vec3 sunColor = mix(vec3(1.0, 0.9, 0.7), vec3(1.0, 0.5, 0.0), 0.3);
    sky = mix(sky, sunColor, sunDisc);
    sky += sunColor * sunGlow * 0.5;

    // Moon disc and subtle glow
    float moonDist = distance(worldDir, normalize(uMoonDir));
    float moonDisc = smoothstep(0.04, 0.015, moonDist);
    float moonGlow = exp(-moonDist * moonDist * 30.0) * 0.3;

    vec3 moonColor = vec3(0.95, 0.95, 0.98);
    sky = mix(sky, moonColor, moonDisc);
    sky += moonColor * moonGlow * 0.3;

    // Smooth cloud deck — drawn last so it covers the discs.
    vec4 clouds = sampleClouds(worldDir, uCameraPos, uTime,
                               uLightDir, uLightColor, uAmbientColor,
                               uCloudCoverage, uCloudHeight, uRenderDistance,
                               uHorizonColor);
    sky = mix(sky, clouds.rgb, clouds.a);

    FragColor = vec4(sky, 1.0);
}
