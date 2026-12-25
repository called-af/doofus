#ifndef CLOUDS_GLSL
#define CLOUDS_GLSL

// ─────────────────────────────────────────────────────────────────────────────
//  Smooth, lightweight cloud deck
//
//  The view ray is intersected with a single horizontal plane and a cheap
//  value-noise FBM builds soft, billowing shapes (no blocky grid, no
//  supersampling). Two things scale with the world render distance:
//
//    * distant octaves are dropped smoothly so far clouds stay cheap and do
//      not shimmer / alias;
//    * the deck fades into the horizon before the edge of the loaded world.
//
//  Lit by whichever light is active (sun by day, moon by night).
//  GLSL 330 compatible (sky.frag).
// ─────────────────────────────────────────────────────────────────────────────

float cloudHash(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

float cloudNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    // Quintic fade keeps the noise C2-continuous so the cloud edges stay silky.
    vec2 u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0);

    float a = cloudHash(i);
    float b = cloudHash(i + vec2(1.0, 0.0));
    float c = cloudHash(i + vec2(0.0, 1.0));
    float d = cloudHash(i + vec2(1.0, 1.0));

    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

// Normalised FBM. `detail` (0..1) drops high-frequency octaves when the cloud
// sample is far away, keeping the shader light and avoiding distant sparkle.
float cloudFBM(vec2 p, float detail)
{
    float n1 = cloudNoise(p);
    float n = n1;

    if (detail > 0.02)
    {
        float n2 = cloudNoise(p * 2.03 + 17.1);
        float mid = n1 * 0.68 + n2 * 0.32;
        n = mix(n1, mid, smoothstep(0.02, 0.35, detail));

        if (detail > 0.40)
        {
            float n3 = cloudNoise(p * 4.07 + 31.7);
            float fine = n1 * 0.60 + n2 * 0.27 + n3 * 0.13;
            n = mix(n, fine, smoothstep(0.40, 1.0, detail));
        }
    }

    return n;
}

// Flat cloud sheet. Returns (non-premultiplied colour, alpha).
vec4 sampleClouds(vec3 rayDir, vec3 camPos, float time,
                  vec3 lightDir, vec3 lightColor, vec3 ambientColor,
                  float coverage, float base, float renderDistance,
                  vec3 horizonColor)
{
    if (coverage <= 0.001 || abs(rayDir.y) < 0.02)
        return vec4(0.0);

    // Ray / plane intersection. Works both below and above the deck.
    float t = (base - camPos.y) / rayDir.y;
    if (t <= 0.0)
        return vec4(0.0);

    // World position of the hit and distance from the camera.
    vec3 hit = camPos + rayDir * t;
    float dist = length(hit.xz - camPos.xz);
    float rd = max(renderDistance, 1.0);

    // Smooth horizon fade tied to the render distance: clouds never reach
    // past the loaded world, and a larger render distance reveals more deck.
    float fadeStart = rd * 2.0;
    float fadeEnd   = rd * 4.0;
    float fade = 1.0 - smoothstep(fadeStart, fadeEnd, dist);
    if (fade <= 0.001)
        return vec4(0.0);

    // Drift along +X like the wind; pattern space is in world units.
    vec2 wind = vec2(time * 3.0, time * 0.35);
    vec2 uv = (hit.xz + wind) * (1.0 / 160.0);

    // Drop detail octaves smoothly as the sample gets far away.
    float detail = 1.0 - smoothstep(rd * 0.5, rd * 1.6, dist);
    float n = cloudFBM(uv, detail);

    float threshold = mix(0.62, 0.30, clamp(coverage, 0.0, 1.0));
    float density = smoothstep(threshold, threshold + 0.16, n);
    if (density <= 0.001)
        return vec4(0.0);

    // Soft self-shading from the density field: thin edges catch the ambient
    // light, thicker cores are brighter.
    float thickness = smoothstep(threshold, threshold + 0.36, n);
    vec3 lit = clamp(lightColor * 0.95 + ambientColor * 0.85, 0.0, 1.0);
    vec3 shadow = clamp(lightColor * 0.55 + ambientColor * 0.75, 0.0, 1.0);
    vec3 cloudColor = mix(shadow, lit, thickness);

    // Sun / moon glow on the cloud sheet.
    float glow = pow(max(dot(rayDir, lightDir), 0.0), 8.0) * 0.20;
    cloudColor += lightColor * glow;

    // Atmospheric haze blends the far deck into the sky horizon colour.
    float haze = smoothstep(fadeStart * 0.55, fadeEnd, dist) * 0.75;
    cloudColor = mix(cloudColor, horizonColor, haze);

    // Avoid the grazing-angle singularity and fade the deck into the horizon.
    float grazing = smoothstep(0.0, 0.04, abs(rayDir.y));
    float alpha = density * grazing * fade * 0.92;

    if (alpha <= 0.002)
        return vec4(0.0);

    return vec4(cloudColor, clamp(alpha, 0.0, 1.0));
}

#endif
