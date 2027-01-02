#pragma once

#include "LiquidType.h"

// Stateless helpers for liquid rendering.
//
// All functions are pure (no state, no I/O) so they can be called safely
// from worker threads during mesh generation.
//
// Adding a new liquid type only requires extending the switch inside each
// function — the mesher and shader don't need to change.
struct LiquidRenderer {

    // ── Surface Y offset ─────────────────────────────────────────────────
    // Returns how much to pull the top face DOWN from the integer block top,
    // in world units, driven by actual continuous water volume [0..1].
    //   volume = 1.0  -> subtle rim inset (0.09 for water, 0.18 for lava)
    //   volume < 1.0  -> proportional surface height (smooth shallow puddles)
    static constexpr float surfaceYOffset(LiquidType type, float volume = 1.0f) {
        const float clamped = (volume < 0.08f) ? 0.08f : ((volume > 1.0f) ? 1.0f : volume);
        const float rimInset = (type == LiquidType::Water) ? 0.09f
                             : (type == LiquidType::Lava)  ? 0.18f
                             : 0.0f;
        const float fullSurface = 1.0f - rimInset;
        return 1.0f - (clamped * fullSurface);
    }

    // ── Emissive light contribution ───────────────────────────────────────
    // Returns how much extra ambient light a liquid cell contributes to its
    // own top face (0=none, 1=fully self-lit).  Used by the mesher to boost
    // the face-light value for lava surfaces so they glow even in shadow.
    static constexpr float faceEmissive(LiquidType type) {
        switch (type) {
        case LiquidType::Lava:  return 1.0f;
        case LiquidType::Water: return 0.0f;
        default:                return 0.0f;
        }
    }

    // ── Transparency ─────────────────────────────────────────────────────
    // Returns true if neighbouring block faces behind this liquid should NOT
    // be culled (i.e. the liquid is see-through).
    static constexpr bool isTransparent(LiquidType type) {
        switch (type) {
        case LiquidType::Water: return true;
        case LiquidType::Lava:  return false; // opaque orange glow
        default:                return false;
        }
    }

    // ── Interaction result ────────────────────────────────────────────────
    // Block that forms when lava contacts water.
    //   isLavaSource=true  → Obsidian  (formed from a deep lava body)
    //   isLavaSource=false → Cobblestone (flowing lava crust)
    static constexpr int interactionBlock(bool isLavaSource) {
        // Returns an int so this header doesn't need to include BlockType.h.
        // Callers cast to BlockType themselves.
        return isLavaSource ? 6 /*Obsidian*/ : 2 /*Stone→Cobblestone placeholder*/;
    }
};

