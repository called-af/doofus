#ifndef SHADOWS_GLSL
#define SHADOWS_GLSL

// Lightweight 3x3 PCF directional shadow lookup.
// Returns shadow amount in [0,1]: 0 = lit, 1 = shadowed.
float sampleDirectionalShadow(sampler2D shadowMap, mat4 lightSpaceMatrix,
                              vec3 worldPos, vec3 normal, vec3 lightDir)
{
    // Normal bias removes most acne on voxel faces without a large depth bias.
    vec3 biasedPos = worldPos + normal * 0.06;
    vec4 lightPos = lightSpaceMatrix * vec4(biasedPos, 1.0);
    vec3 proj = lightPos.xyz / lightPos.w;
    proj = proj * 0.5 + 0.5;

    if (proj.x < 0.0 || proj.x > 1.0 ||
        proj.y < 0.0 || proj.y > 1.0 ||
        proj.z > 1.0)
        return 0.0;

    float ndotl = max(dot(normal, lightDir), 0.0);
    float bias = max(0.00040 * (1.0 - ndotl), 0.00010);

    vec2 texelSize = 1.0 / vec2(textureSize(shadowMap, 0));
    float shadow = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            float closest = texture(shadowMap, proj.xy + vec2(x, y) * texelSize).r;
            shadow += (proj.z - bias > closest) ? 1.0 : 0.0;
        }
    }
    shadow /= 9.0;

    // Softly fade at the map border so the limited shadow radius has no hard seam.
    float edge = min(min(proj.x, 1.0 - proj.x), min(proj.y, 1.0 - proj.y));
    float fade = smoothstep(0.0, 0.08, edge);
    return shadow * fade;
}

#endif
