#version 460 core

#include "lighting/shadows.glsl"

layout(early_fragment_tests) in;

in vec2  TexCoord;
flat in int   TexLayer;
in vec3  FragPos;
in float FaceLight;
in vec3  Normal;
in float vSpawnT;   // 0..1 spawn animation progress
in vec2  vTint;     // biome colormap uv (temperature, humidity)
flat in int vLiquid; // 0 = solid, otherwise liquid id

out vec4 FragColor;

uniform mat4 view;
uniform sampler2DArray atlas;

// Liquid metadata (indexed by liquid id; id 0 unused).
uniform float uLiquidEmissive[8];
uniform float uLiquidWave[8];
uniform float uLiquidWaveFreq[8];
uniform float uLiquidGlow[8];
uniform float uLiquidFogBlend[8];
uniform vec3 uLiquidFogTint[8];

uniform vec3  cameraPos;
uniform vec3  fogColor;
uniform float fogStart;
uniform float fogEnd;

uniform vec3  uLightDir;
uniform vec3  uLightColor;
uniform vec3  uAmbientColor;
uniform int   uIsLOD;
uniform float uTime;

// Biome colormap tint (Minecraft-style grass colormap lookup).
// Sampled with per-vertex climate uv baked by the CPU meshers.
uniform sampler2D uBiomeColormap;

// Directional shadow map (terrain / placed blocks cast and receive shadows).
uniform sampler2D uShadowMap;
uniform mat4  uLightSpaceMatrix;
uniform int   uShadowEnabled;
uniform float uShadowStrength;

// ─────────────────────────────────────────────────────────────────────────────
//  Point Lights — up to 8 omni lights with realistic attenuation
// ─────────────────────────────────────────────────────────────────────────────
struct PointLight {
    vec3  position;
    vec3  color;
    float radius;
    float intensity;
};
uniform int        uNumPointLights;
uniform PointLight uPointLights[8];

// ─────────────────────────────────────────────────────────────────────────────
//  Phong Specular
// ─────────────────────────────────────────────────────────────────────────────
vec3 calcSpecular(vec3 normal, vec3 lightDir, vec3 viewDir, vec3 lightColor)
{
    vec3 reflectDir = reflect(-lightDir, normal);
    float spec      = pow(max(dot(viewDir, reflectDir), 0.0), 16.0);
    return lightColor * spec * 0.12;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Exponential-squared fog
// ─────────────────────────────────────────────────────────────────────────────
float calcFogFactor(float dist, float fStart, float fEnd)
{
    if (dist <= fStart) return 1.0;
    float t = clamp((dist - fStart) / (fEnd - fStart), 0.0, 1.0);
    return 1.0 - t * t;
}

// ─────────────────────────────────────────────────────────────────────────────
//  Biome foliage & grass tint — colormap texture lookup (no per-pixel noise)
// ─────────────────────────────────────────────────────────────────────────────
vec3 sampleBiomeTint(int layer)
{
    vec3 tint = texture(uBiomeColormap, clamp(vTint, 0.0, 1.0)).rgb;

    // Per-species leaf hue variation relative to the grass colormap color.
    if      (layer == 18) tint *= vec3(0.89, 0.93, 0.85); // OakLeaves
    else if (layer == 19) tint *= vec3(1.15, 1.08, 1.15); // BirchLeaves
    else if (layer == 20) tint *= vec3(0.57, 0.70, 1.04); // PineLeaves

    return tint;
}

void main()
{
    vec4 texColor = texture(atlas, vec3(fract(TexCoord), TexLayer));
    if (texColor.a < 0.01) discard;
    float alpha = texColor.a;

    // Apply biome colormap tinting to grayscale grass & leaf textures.
    // On grass_side (Layer 1), only tint the grayscale grass overhang pixels
    // and leave the brown dirt pixels untouched.
    if (TexLayer == 0 || TexLayer == 18 || TexLayer == 19 || TexLayer == 20) {
        texColor.rgb *= sampleBiomeTint(TexLayer);
    } else if (TexLayer == 1) {
        float chroma = max(abs(texColor.r - texColor.g), abs(texColor.g - texColor.b));
        if (chroma < 0.04) {
            texColor.rgb *= sampleBiomeTint(0);
        }
    }

    // Exact geometric face normal computed from derivatives (perfect voxel + slope normals)
    vec3 geomNormal = normalize(cross(dFdx(FragPos), dFdy(FragPos)));
    if (!gl_FrontFacing) geomNormal = -geomNormal;

    float ndotl = max(dot(geomNormal, uLightDir), 0.0);

    // ─── Directional Shadow Map ──────────────────────────────────────────
    float shadowFactor = 1.0;
    if (uIsLOD == 0 && uShadowEnabled == 1 && ndotl > 0.0) {
        float shadow = sampleDirectionalShadow(
            uShadowMap, uLightSpaceMatrix, FragPos, geomNormal, uLightDir);
        shadowFactor = 1.0 - shadow * uShadowStrength;
    }

    // ─── Diffuse (Lambert) ────────────────────────────────────────────────
    vec3 direct = uLightColor * ndotl * shadowFactor;

    // ─── Phong Specular ─────────────────────────────────────────────────
    vec3 specular = vec3(0.0);
    if (uIsLOD == 0 && ndotl > 0.0) {
        vec3 viewDir = normalize(cameraPos - FragPos);
        specular = calcSpecular(geomNormal, uLightDir, viewDir, uLightColor) * shadowFactor;
    }

    // ─── Combined lighting ────────────────────────────────────────────────
    vec3 light = uAmbientColor + direct + specular;
    light     *= FaceLight;

    // ─── Point Lights (local omni sources — torches, lava glow, etc.) ────
    if (uIsLOD == 0) {
        for (int i = 0; i < uNumPointLights; ++i) {
            float dist = length(uPointLights[i].position - FragPos);
            if (dist < uPointLights[i].radius) {
                // Quadratic attenuation: full at dist=0, zero at dist=radius
                float att = 1.0 / (1.0 + 0.09 * dist + 0.032 * dist * dist);
                // Smooth falloff at edge of radius
                att *= (1.0 - smoothstep(uPointLights[i].radius * 0.75, uPointLights[i].radius, dist));
                vec3 toLight = normalize(uPointLights[i].position - FragPos);
                float nDotPL = max(dot(geomNormal, toLight), 0.0);
                light += uPointLights[i].color * uPointLights[i].intensity * att * (0.6 + 0.4 * nDotPL);
            }
        }
    }

    if (uIsLOD == 1) {
        light = mix(light, vec3(dot(light, vec3(0.299, 0.587, 0.114))), 0.15);
        light = max(light, vec3(0.12));
    } else {
        light = max(light, vec3(0.07));
    }

    vec3 lit   = texColor.rgb * light;

    // ─── Emissive Glow & Material Shading Enhancements ───────────────────
int liquidId = vLiquid;
bool isLiquid = liquidId > 0 && liquidId < 8;
if (isLiquid) {
    float liquidWaveAmp = uLiquidWave[liquidId];
    float liquidWaveFreq = uLiquidWaveFreq[liquidId];
    float wave1 = sin(FragPos.x * 0.9 + FragPos.z * 0.9 + uTime * liquidWaveFreq);
    float wave2 = cos(FragPos.x * 0.6 - FragPos.z * 0.7 - uTime * liquidWaveFreq * 0.7);
    float wave = 0.5 + 0.5 * (wave1 * 0.5 + wave2 * 0.5) * liquidWaveAmp;

    if (uLiquidEmissive[liquidId] > 0.001) {
        // Self-lit magma: strong pulsing core (non-Minecraft, volumetric feel).
        float heatPulse = 0.88 + 0.12 * wave;
        vec3 lavaCore = texColor.rgb * vec3(1.35, 1.15, 0.85) * heatPulse;
        lit = mix(lit * 0.25 + lavaCore * uLiquidGlow[liquidId], lavaCore, uLiquidEmissive[liquidId] * 0.85);
    } else {
        // Water: multi-frequency procedural ripples, Fresnel glint & subtle foam crest.
        float w1 = sin(FragPos.x * 0.85 + FragPos.z * 0.75 + uTime * liquidWaveFreq);
        float w2 = cos(FragPos.x * 1.45 - FragPos.z * 1.15 - uTime * liquidWaveFreq * 0.85);
        float w3 = sin((FragPos.x - FragPos.z) * 2.35 + uTime * liquidWaveFreq * 1.35);
        float ripple = (w1 * 0.45 + w2 * 0.35 + w3 * 0.20) * liquidWaveAmp;

        vec3 viewDirW = normalize(cameraPos - FragPos);
        float fresnel = pow(1.0 - max(dot(geomNormal, viewDirW), 0.0), 3.0);

        // Use a smooth base tint with only a light texture contribution so the
        // 16x16 atlas texels never read as blocky tiles across the surface.
        vec3 waterAlbedo  = mix(vec3(0.20, 0.56, 0.80), texColor.rgb, 0.22);
        vec3 waterLit     = waterAlbedo * light;
        vec3 deepWater    = vec3(0.05, 0.20, 0.36) * light;
        vec3 shallowWater = waterLit * vec3(0.86, 0.98, 1.06);
        lit = mix(shallowWater, deepWater, clamp(fresnel * 0.58 + 0.16, 0.0, 0.78));

        // Animated specular sky glint & subtle crest foam.
        float crest = smoothstep(0.55, 0.95, 0.5 + 0.5 * ripple);
        lit += vec3(0.08, 0.16, 0.22) * fresnel;
        lit += vec3(0.045, 0.085, 0.11) * (0.5 + 0.5 * ripple);
        lit = mix(lit, vec3(0.86, 0.93, 0.97) * max(light, vec3(0.35)), crest * 0.14);

        // Fresnel-driven opacity: water is clearer looking straight down, and
        // nearly mirror-opaque at grazing angles / from a distance.
        alpha = mix(0.92, 0.98, clamp(fresnel, 0.0, 1.0));
    }
}
else if (TexLayer == 9) {
    // Layer 9: Cinder / Burning Embers
    float emberPulse = 0.5 + 0.5 * sin(FragPos.x * 3.2 + FragPos.z * 3.2 + uTime * 2.8);
    vec3 emberGlow = vec3(0.55, 0.18, 0.03) * (emberPulse * emberPulse);
    lit += emberGlow * (1.0 - ndotl * 0.4);
}
// ─── Fog ──────────────────────────────────────────────────────────────
    float dist              = length(FragPos - cameraPos);
    float effectiveFogStart = (uIsLOD == 1) ? fogStart * 0.75 : fogStart;
    float ff                = calcFogFactor(dist, effectiveFogStart, fogEnd);
    
    vec3 effectiveFogColor  = fogColor;
    if (isLiquid) {
        // Liquid fog tint (water is subtle, lava is warm).
        effectiveFogColor = mix(fogColor, uLiquidFogTint[liquidId],
                                uLiquidFogBlend[liquidId]);
        if (uLiquidEmissive[liquidId] > 0.001)
            ff = clamp(ff * 1.12, 0.0, 1.0);
    }

    vec3 color = mix(effectiveFogColor, lit, ff);

    if (isLiquid && uLiquidEmissive[liquidId] <= 0.001)
        alpha = mix(1.0, alpha, ff);

    // ─── Spawn animation: fade-in ────────────────────────────────────────────
    if (vSpawnT < 1.0) {
        float fadeStart = (uIsLOD == 1) ? 0.3 : 0.0;
        float fadeT     = clamp((vSpawnT - fadeStart) / (1.0 - fadeStart), 0.0, 1.0);
        fadeT           = fadeT * fadeT * (3.0 - 2.0 * fadeT);
        color           = mix(fogColor, color, fadeT);
        alpha          *= fadeT;
    }

    FragColor = vec4(color, alpha);
}
