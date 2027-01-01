#pragma once

#include "LiquidType.h"
#include "../../core/Setting.h"

#include <cstdint>
#include <memory>

// Lazy, sparse per-column vertical run storage for liquid cells.
//
// Design (v2 overhaul)
// --------------------
// - Dry chunks (the majority of the world) pay ONLY 8 bytes (a null unique_ptr)
//   instead of ~25 KB of zero-initialized arrays and memset overhead.
// - Storage is allocated lazily on the first non-None write and tracks cached
//   [minY, maxY] bounds so GreedyMesher skips empty Y ranges in O(1).
// - Source bits live in a flat bitfield inside Data to keep run iteration hot.
//
// Source semantics
// ----------------
// A "source" cell is a terrain-placed, permanent liquid cell — LiquidDynamics
// never drains or moves it (though source lava touching water still turns into
// Obsidian).
class LiquidStorage {
public:
    static constexpr int SIZE   = 16;
    static constexpr int HEIGHT = Setting::worldHeight;
    static constexpr int kMaxRunsPerColumn = 12;

    struct Run {
        uint16_t bottomY = 0;
        uint16_t topY    = 0;
        uint8_t  type    = 0; // LiquidType
        uint8_t  level   = 0; // 0 = source/full, 1..7 = flowing distance
    };

    struct Column {
        uint8_t runCount = 0;
        Run     runs[kMaxRunsPerColumn];
    };

    LiquidStorage() = default;
    ~LiquidStorage() = default;

    // Non-copyable (unique_ptr), movable.
    LiquidStorage(const LiquidStorage &) = delete;
    LiquidStorage &operator=(const LiquidStorage &) = delete;
    LiquidStorage(LiquidStorage &&) noexcept = default;
    LiquidStorage &operator=(LiquidStorage &&) noexcept = default;

    void reset();
    void clearColumn(int x, int z);

    // ── Type & level queries ──────────────────────────────────────────────
    LiquidType get(int x, int y, int z) const;
    uint8_t    getLevel(int x, int y, int z) const;

    // ── Type mutations ────────────────────────────────────────────────────
    // set() sets a single cell's type (level 0) and preserves its source flag.
    void set(int x, int y, int z, LiquidType type);

    // setWithLevel() sets both type and flow level (0 = source/full, 1..7 = flowing).
    void setWithLevel(int x, int y, int z, LiquidType type, uint8_t level);

    // setSource() sets the type (level 0) AND marks the cell as a permanent source.
    void setSource(int x, int y, int z, LiquidType type);

    // fillRun() fills a Y span with a liquid type and optionally marks source.
    void fillRun(int x, int z, int bottomY, int topY, LiquidType type,
                 bool markSource = false);

    // ── Source flag queries ───────────────────────────────────────────────
    bool isSource(int x, int y, int z) const;
    void clearSource(int x, int y, int z);

    // ── O(1) metadata & misc ──────────────────────────────────────────────
    int           runCount(int x, int z) const;
    const Column &column(int x, int z)   const;
    bool          hasAny()               const { return data_ && data_->totalRuns > 0; }
    int           minY()                 const { return data_ ? data_->minY : HEIGHT; }
    int           maxY()                 const { return data_ ? data_->maxY : -1; }

private:
    static constexpr int kWords = (HEIGHT + 31) / 32;

    struct Data {
        Column   columns[SIZE][SIZE]{};
        uint32_t sourceMap[SIZE][SIZE][kWords]{};
        int      totalRuns = 0;
        int      minY      = HEIGHT;
        int      maxY      = -1;
    };

    std::unique_ptr<Data> data_;

    static bool validColumn(int x, int z) {
        return x >= 0 && x < SIZE && z >= 0 && z < SIZE;
    }

    Data &ensureData();
    void  updateBoundsAfterWrite(int bottomY, int topY);
    void  setSourceBit(int x, int y, int z, bool val);
    bool  getSourceBit(int x, int y, int z) const;
};
