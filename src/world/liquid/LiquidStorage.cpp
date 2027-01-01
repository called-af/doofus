#include "LiquidStorage.h"

#include <algorithm>
#include <cstring>

namespace {

constexpr LiquidStorage::Column kEmptyColumn{};

struct PushCtx {
    LiquidStorage::Run out[LiquidStorage::kMaxRunsPerColumn + 2];
    int count = 0;

    void push(int bottom, int top, LiquidType t, uint8_t level = 0) {
        if (t == LiquidType::None || bottom > top) return;
        if (bottom < 0) bottom = 0;
        if (top >= LiquidStorage::HEIGHT) top = LiquidStorage::HEIGHT - 1;
        if (bottom > top) return;
        if (count > 0) {
            auto &last = out[count - 1];
            if (static_cast<LiquidType>(last.type) == t &&
                last.level == level &&
                bottom <= static_cast<int>(last.topY) + 1) {
                last.topY = static_cast<uint16_t>(
                    std::max<int>(last.topY, top));
                return;
            }
        }
        if (count >= LiquidStorage::kMaxRunsPerColumn + 1) return;
        out[count++] = {static_cast<uint16_t>(bottom),
                        static_cast<uint16_t>(top),
                        static_cast<uint8_t>(t),
                        level};
    }
};

} // namespace

LiquidStorage::Data &LiquidStorage::ensureData() {
    if (!data_)
        data_ = std::make_unique<Data>();
    return *data_;
}

void LiquidStorage::updateBoundsAfterWrite(int bottomY, int topY) {
    if (!data_) return;
    if (bottomY < data_->minY) data_->minY = bottomY;
    if (topY > data_->maxY)    data_->maxY = topY;
}

void LiquidStorage::setSourceBit(int x, int y, int z, bool val) {
    if (!validColumn(x, z) || y < 0 || y >= HEIGHT) return;
    if (!val && !data_) return;
    Data &d = ensureData();
    uint32_t &word = d.sourceMap[x][z][y >> 5];
    const uint32_t bit = 1u << (y & 31);
    if (val) word |=  bit;
    else     word &= ~bit;
}

bool LiquidStorage::getSourceBit(int x, int y, int z) const {
    if (!data_ || !validColumn(x, z) || y < 0 || y >= HEIGHT) return false;
    return (data_->sourceMap[x][z][y >> 5] >> (y & 31)) & 1u;
}

void LiquidStorage::reset() {
    data_.reset();
}

void LiquidStorage::clearColumn(int x, int z) {
    if (!data_ || !validColumn(x, z)) return;
    data_->totalRuns -= data_->columns[x][z].runCount;
    data_->columns[x][z].runCount = 0;
    std::memset(data_->sourceMap[x][z], 0, sizeof(data_->sourceMap[x][z]));
    if (data_->totalRuns <= 0)
        data_.reset();
}

LiquidType LiquidStorage::get(int x, int y, int z) const {
    if (!data_ || !validColumn(x, z) || y < 0 || y >= HEIGHT)
        return LiquidType::None;
    if (y < data_->minY || y > data_->maxY)
        return LiquidType::None;

    const Column &col = data_->columns[x][z];
    for (int i = 0; i < col.runCount; ++i) {
        const Run &r = col.runs[i];
        if (y < r.bottomY) return LiquidType::None;
        if (y <= r.topY)   return static_cast<LiquidType>(r.type);
    }
    return LiquidType::None;
}

uint8_t LiquidStorage::getLevel(int x, int y, int z) const {
    if (!data_ || !validColumn(x, z) || y < 0 || y >= HEIGHT)
        return 0;
    if (y < data_->minY || y > data_->maxY)
        return 0;

    const Column &col = data_->columns[x][z];
    for (int i = 0; i < col.runCount; ++i) {
        const Run &r = col.runs[i];
        if (y < r.bottomY) return 0;
        if (y <= r.topY)   return r.level;
    }
    return 0;
}

bool LiquidStorage::isSource(int x, int y, int z) const {
    return getSourceBit(x, y, z);
}

void LiquidStorage::clearSource(int x, int y, int z) {
    setSourceBit(x, y, z, false);
}

void LiquidStorage::set(int x, int y, int z, LiquidType type) {
    setWithLevel(x, y, z, type, 0);
}

void LiquidStorage::setWithLevel(int x, int y, int z, LiquidType type, uint8_t level) {
    if (!validColumn(x, z) || y < 0 || y >= HEIGHT) return;
    if (type == LiquidType::None && !data_) return;

    Data &d = ensureData();
    Column &col = d.columns[x][z];
    PushCtx ctx;

    bool inserted = false;
    for (int i = 0; i < col.runCount; ++i) {
        const Run r = col.runs[i];
        if (static_cast<int>(r.topY) < y) {
            ctx.push(r.bottomY, r.topY, static_cast<LiquidType>(r.type), r.level);
        } else if (static_cast<int>(r.bottomY) > y) {
            if (!inserted && type != LiquidType::None) {
                ctx.push(y, y, type, level);
                inserted = true;
            }
            ctx.push(r.bottomY, r.topY, static_cast<LiquidType>(r.type), r.level);
        } else {
            if (static_cast<int>(r.bottomY) < y)
                ctx.push(r.bottomY, y - 1, static_cast<LiquidType>(r.type), r.level);
            if (!inserted && type != LiquidType::None) {
                ctx.push(y, y, type, level);
                inserted = true;
            }
            if (static_cast<int>(r.topY) > y)
                ctx.push(y + 1, r.topY, static_cast<LiquidType>(r.type), r.level);
        }
    }
    if (!inserted && type != LiquidType::None)
        ctx.push(y, y, type, level);

    if (type == LiquidType::None)
        setSourceBit(x, y, z, false);

    const uint8_t newCount = static_cast<uint8_t>(std::min(ctx.count, kMaxRunsPerColumn));
    d.totalRuns += static_cast<int>(newCount) - static_cast<int>(col.runCount);
    col.runCount = newCount;
    for (int i = 0; i < col.runCount; ++i)
        col.runs[i] = ctx.out[i];

    if (d.totalRuns <= 0) {
        data_.reset();
    } else if (type != LiquidType::None) {
        updateBoundsAfterWrite(y, y);
    }
}

void LiquidStorage::setSource(int x, int y, int z, LiquidType type) {
    setWithLevel(x, y, z, type, 0);
    if (type != LiquidType::None)
        setSourceBit(x, y, z, true);
}

void LiquidStorage::fillRun(int x, int z, int bottomY, int topY,
                            LiquidType type, bool markSource) {
    if (!validColumn(x, z)) return;
    bottomY = std::max(bottomY, 0);
    topY    = std::min(topY, HEIGHT - 1);
    if (bottomY > topY) return;
    if (type == LiquidType::None && !data_) return;

    Data &d = ensureData();
    Column &col = d.columns[x][z];
    PushCtx ctx;

    bool inserted = false;
    for (int i = 0; i < col.runCount; ++i) {
        const Run r  = col.runs[i];
        const int rb = r.bottomY;
        const int rt = r.topY;
        if (rt < bottomY) {
            ctx.push(rb, rt, static_cast<LiquidType>(r.type), r.level);
            continue;
        }
        if (rb > topY) {
            if (!inserted && type != LiquidType::None) {
                ctx.push(bottomY, topY, type, 0);
                inserted = true;
            }
            ctx.push(rb, rt, static_cast<LiquidType>(r.type), r.level);
            continue;
        }
        if (rb < bottomY)
            ctx.push(rb, bottomY - 1, static_cast<LiquidType>(r.type), r.level);
        if (!inserted && type != LiquidType::None) {
            ctx.push(bottomY, topY, type, 0);
            inserted = true;
        }
        if (rt > topY)
            ctx.push(topY + 1, rt, static_cast<LiquidType>(r.type), r.level);
    }
    if (!inserted && type != LiquidType::None)
        ctx.push(bottomY, topY, type, 0);

    const uint8_t newCount = static_cast<uint8_t>(std::min(ctx.count, kMaxRunsPerColumn));
    d.totalRuns += static_cast<int>(newCount) - static_cast<int>(col.runCount);
    col.runCount = newCount;
    for (int i = 0; i < col.runCount; ++i)
        col.runs[i] = ctx.out[i];

    if (type == LiquidType::None) {
        for (int y = bottomY; y <= topY; ++y)
            setSourceBit(x, y, z, false);
        if (d.totalRuns <= 0)
            data_.reset();
    } else {
        if (markSource) {
            for (int y = bottomY; y <= topY; ++y)
                setSourceBit(x, y, z, true);
        }
        updateBoundsAfterWrite(bottomY, topY);
    }
}

int LiquidStorage::runCount(int x, int z) const {
    if (!data_ || !validColumn(x, z)) return 0;
    return data_->columns[x][z].runCount;
}

const LiquidStorage::Column &LiquidStorage::column(int x, int z) const {
    if (!data_ || !validColumn(x, z)) return kEmptyColumn;
    return data_->columns[x][z];
}
