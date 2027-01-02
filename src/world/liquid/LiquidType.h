#pragma once

#include <cstdint>
#include <glm/glm.hpp>

// Separate liquid species (never BlockType).
enum class LiquidType : uint8_t {
    None = 0,
    Water = 1,
    Lava = 2
};

static constexpr int kMaxLiquidTypes = 8;

// Compact POD metadata shared by meshers, shaders, and liquid dynamics.
struct LiquidProperties {
    int textureLayer = 0;
    float emissive = 0.0f;        // 0 = lit fluid, 1 = self-lit magma
    float wave = 0.0f;            // animated surface ripple strength
    float waveFreq = 0.0f;        // time frequency of surface wave
    float glow = 0.0f;            // emissive warmth
    float fogBlend = 0.0f;        // how strongly the liquid tints local fog
    glm::vec3 fogTint = glm::vec3(1.0f);

    static const LiquidProperties &get(LiquidType type) {
        static const LiquidProperties kNone{};
        static const LiquidProperties kWater = [] {
            LiquidProperties p;
            p.textureLayer = 13;
            p.emissive = 0.0f;
            p.wave = 1.0f;
            p.waveFreq = 1.8f;
            p.glow = 0.035f;
            p.fogBlend = 0.08f;
            p.fogTint = glm::vec3(0.45f, 0.72f, 0.88f);
            return p;
        }();
        static const LiquidProperties kLava = [] {
            LiquidProperties p;
            p.textureLayer = 6;
            p.emissive = 1.0f;
            p.wave = 0.28f;
            p.waveFreq = 0.55f;
            p.glow = 1.0f;
            p.fogBlend = 0.22f;
            p.fogTint = glm::vec3(0.65f, 0.25f, 0.08f);
            return p;
        }();

        switch (type) {
        case LiquidType::Water: return kWater;
        case LiquidType::Lava:  return kLava;
        default:                return kNone;
        }
    }
};
