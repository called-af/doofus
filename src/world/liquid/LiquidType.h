#pragma once

#include <cstdint>
#include <glm/glm.hpp>

// Separate liquid/dynamic species. Liquids are intentionally NOT BlockType
// values: they live in their own compact storage so future liquids can share
// rendering, queries and dynamics without touching the solid block atlas enum.
enum class LiquidType : uint8_t {
    None = 0,
    Water = 1,
    Lava = 2
};

static constexpr int kMaxLiquidTypes = 8;

// Reusable metadata shared by CPU meshers, shaders and liquid dynamics.
// Keep this POD-friendly: values are uploaded to the block shader as arrays
// indexed by (int)LiquidType.
struct LiquidProperties {
    int textureLayer = 0;
    float emissive = 0.0f;        // 0 = normal lit fluid, 1 = self-lit magma
    float wave = 0.0f;            // animated surface ripple strength
    float waveFreq = 0.0f;        // time frequency of the surface wave
    float glow = 0.0f;            // additive/emissive warmth
    float viscosity = 0.0f;       // 0 = water-like, 1 = thick lava
    float flowInterval = 0.10f;   // seconds between flow events
    float fallInterval = 0.06f;   // seconds between gravity steps
    float fogBlend = 0.0f;        // how strongly the liquid tints local fog
    glm::vec3 fogTint = glm::vec3(1.0f);
    int minRetainedBelow = 0;     // source cells that must stay behind
    int spreadLevelThreshold = 1; // minimum column-height difference
    int maxSpread = 7;            // max horizontal distance from source/waterfall

    static const LiquidProperties &get(LiquidType type) {
        static const LiquidProperties kNone{};
        static const LiquidProperties kWater = [] {
            LiquidProperties p;
            p.textureLayer = 13;
            p.emissive = 0.0f;
            p.wave = 1.0f;
            p.waveFreq = 1.8f;
            p.glow = 0.035f;
            p.viscosity = 0.12f;
            p.flowInterval = 0.08f;
            p.fallInterval = 0.04f;
            p.fogBlend = 0.0f;
            p.fogTint = glm::vec3(0.70f, 0.84f, 0.95f);
            p.minRetainedBelow = 1;
            p.spreadLevelThreshold = 2;
            p.maxSpread = 7;
            return p;
        }();
        static const LiquidProperties kLava = [] {
            LiquidProperties p;
            p.textureLayer = 6;
            p.emissive = 1.0f;
            p.wave = 0.28f;
            p.waveFreq = 0.55f;
            p.glow = 1.0f;
            p.viscosity = 0.94f;
            p.flowInterval = 0.85f;
            p.fallInterval = 0.18f;
            p.fogBlend = 0.22f;
            p.fogTint = glm::vec3(0.65f, 0.25f, 0.08f);
            p.minRetainedBelow = 2;
            p.spreadLevelThreshold = 3;
            p.maxSpread = 4;
            return p;
        }();

        switch (type) {
        case LiquidType::Water:
            return kWater;
        case LiquidType::Lava:
            return kLava;
        default:
            return kNone;
        }
    }
};
