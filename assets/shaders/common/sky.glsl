#ifndef SKY_GLSL
#define SKY_GLSL

// Shared sky gradient. Used by the sky dome and by block reflections so the
// reflected sky always matches what is actually overhead.
vec3 skyGradient(vec3 dir, vec3 topColor, vec3 horizonColor, vec3 bottomColor)
{
    float t = clamp(dir.y, -1.0, 1.0) * 0.5 + 0.5;

    vec3 sky = mix(bottomColor, horizonColor, smoothstep(0.0, 0.5, t));
    return mix(sky, topColor, smoothstep(0.5, 1.0, t));
}

#endif
