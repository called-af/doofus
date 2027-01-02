#include "LiquidStorage.h"

#include <algorithm>
#include <cmath>
#include <mutex>

namespace {

struct PushCtx {
    LiquidStorage::Run out[LiquidStorage::kMaxRunsPerColumn + 2];
    int count = 0;

    void push(int bottom, int top, LiquidType t, uint8_t mass) {
        if (t == LiquidType::None || mass == 0 || bottom > top) return;
        if (mass > LiquidStorage::kFullMass) mass = LiquidStorage::kFullMass;
        if (bottom < 0) bottom = 0;
        if (top >= LiquidStorage::HEIGHT) top = LiquidStorage::HEIGHT - 1;
        if (bottom > top) return;

        if (count > 0) {
            auto &last = out[count - 1];
            if (static_cast<LiquidType>(last.type) == t &&
                last.mass == mass &&
                bottom <= static_cast<int>(last.topY) + 1) {
                last.topY = static_cast<uint16_t>(std::max<int>(last.topY, top));
                return;
            }
        }
        if (count >= LiquidStorage::kMaxRunsPerColumn + 1) return;
        out[count++] = {static_cast<uint16_t>(bottom),
                        static_cast<uint16_t>(top),
                        static_cast<uint8_t>(t),
                        mass};
    }
};

uint8_t volumeToMass(float volume) {
    if (volume <= 0.0f) return 0;
    const int m = static_cast<int>(std::lround(std::clamp(volume, 0.0f, 1.0f) * LiquidStorage::kFullMass));
    return static_cast<uint8_t>(std::clamp(m, 0, static_cast<int>(LiquidStorage::kFullMass)));
}

} // namespace

LiquidStorage::Data &LiquidStorage::ensureDataUnlocked() {
    if (!data_)
        data_ = std::make_unique<Data>();
    return *data_;
}

void LiquidStorage::updateBoundsAfterWriteUnlocked(int bottomY, int topY) {
    if (!data_) return;
    if (bottomY < data_->minY) data_->minY = bottomY;
    if (topY > data_->maxY)    data_->maxY = topY;
}

const LiquidStorage::Run *LiquidStorage::findRunUnlocked(int x, int y, int z) const {
    if (!data_ || !validColumn(x, z) || y < 0 || y >= HEIGHT)
        return nullptr;
    if (y < data_->minY || y > data_->maxY)
        return nullptr;

    const Column &col = data_->columns[x][z];
    const int n = std::min<int>(col.runCount, kMaxRunsPerColumn);
    for (int i = 0; i < n; ++i) {
        const Run &r = col.runs[i];
        if (y < r.bottomY) return nullptr;
        if (y <= r.topY)   return &r;
    }
    return nullptr;
}

void LiquidStorage::reset() {
    std::unique_lock lock(mutex_);
    data_.reset();
}

void LiquidStorage::clearColumn(int x, int z) {
    std::unique_lock lock(mutex_);
    if (!data_ || !validColumn(x, z)) return;
    data_->totalRuns -= data_->columns[x][z].runCount;
    data_->columns[x][z].runCount = 0;
    if (data_->totalRuns <= 0)
        data_.reset();
}

LiquidType LiquidStorage::get(int x, int y, int z) const {
    std::shared_lock lock(mutex_);
    const Run *r = findRunUnlocked(x, y, z);
    return r ? static_cast<LiquidType>(r->type) : LiquidType::None;
}

uint8_t LiquidStorage::getMass(int x, int y, int z) const {
    std::shared_lock lock(mutex_);
    const Run *r = findRunUnlocked(x, y, z);
    return r ? r->mass : 0;
}

float LiquidStorage::getVolume(int x, int y, int z) const {
    std::shared_lock lock(mutex_);
    const Run *r = findRunUnlocked(x, y, z);
    return r ? (static_cast<float>(r->mass) / static_cast<float>(kFullMass)) : 0.0f;
}

uint8_t LiquidStorage::getLevel(int x, int y, int z) const {
    std::shared_lock lock(mutex_);
    const Run *r = findRunUnlocked(x, y, z);
    if (!r || r->mass == 0) return 0;
    return static_cast<uint8_t>(std::clamp((kFullMass - r->mass) / 2, 0, 7));
}

bool LiquidStorage::isSource(int x, int y, int z) const {
    // No Minecraft infinite sources: a full cell simply has mass == kFullMass.
    return getMass(x, y, z) == kFullMass;
}

void LiquidStorage::set(int x, int y, int z, LiquidType type) {
    std::unique_lock lock(mutex_);
    setMassUnlocked(x, y, z, type, type == LiquidType::None ? 0 : kFullMass);
}

void LiquidStorage::setMass(int x, int y, int z, LiquidType type, uint8_t mass) {
    std::unique_lock lock(mutex_);
    setMassUnlocked(x, y, z, type, mass);
}

void LiquidStorage::setVolume(int x, int y, int z, LiquidType type, float volume) {
    std::unique_lock lock(mutex_);
    setMassUnlocked(x, y, z, type, type == LiquidType::None ? 0 : volumeToMass(volume));
}

void LiquidStorage::setWithLevel(int x, int y, int z, LiquidType type, uint8_t level) {
    std::unique_lock lock(mutex_);
    if (type == LiquidType::None) {
        setMassUnlocked(x, y, z, LiquidType::None, 0);
        return;
    }
    const int mass = std::clamp(static_cast<int>(kFullMass) - static_cast<int>(level) * 2,
                                1, static_cast<int>(kFullMass));
    setMassUnlocked(x, y, z, type, static_cast<uint8_t>(mass));
}

void LiquidStorage::setSource(int x, int y, int z, LiquidType type) {
    std::unique_lock lock(mutex_);
    setMassUnlocked(x, y, z, type, type == LiquidType::None ? 0 : kFullMass);
}

void LiquidStorage::setMassUnlocked(int x, int y, int z, LiquidType type, uint8_t mass) {
    if (!validColumn(x, z) || y < 0 || y >= HEIGHT) return;
    if (mass > kFullMass) mass = kFullMass;
    const bool erase = (type == LiquidType::None || mass == 0);
    if (erase && !data_) return;

    Data &d = ensureDataUnlocked();
    Column &col = d.columns[x][z];
    PushCtx ctx;

    bool inserted = false;
    const int n = std::min<int>(col.runCount, kMaxRunsPerColumn);
    for (int i = 0; i < n; ++i) {
        const Run r = col.runs[i];
        const LiquidType rt = static_cast<LiquidType>(r.type);
        if (static_cast<int>(r.topY) < y) {
            ctx.push(r.bottomY, r.topY, rt, r.mass);
        } else if (static_cast<int>(r.bottomY) > y) {
            if (!inserted && !erase) {
                ctx.push(y, y, type, mass);
                inserted = true;
            }
            ctx.push(r.bottomY, r.topY, rt, r.mass);
        } else {
            if (static_cast<int>(r.bottomY) < y)
                ctx.push(r.bottomY, y - 1, rt, r.mass);
            if (!inserted && !erase) {
                ctx.push(y, y, type, mass);
                inserted = true;
            }
            if (static_cast<int>(r.topY) > y)
                ctx.push(y + 1, r.topY, rt, r.mass);
        }
    }
    if (!inserted && !erase)
        ctx.push(y, y, type, mass);

    const uint8_t newCount = static_cast<uint8_t>(std::min(ctx.count, kMaxRunsPerColumn));
    d.totalRuns += static_cast<int>(newCount) - static_cast<int>(col.runCount);
    col.runCount = newCount;
    for (int i = 0; i < col.runCount; ++i)
        col.runs[i] = ctx.out[i];

    if (d.totalRuns <= 0) {
        data_.reset();
    } else if (!erase) {
        updateBoundsAfterWriteUnlocked(y, y);
    }
}

void LiquidStorage::fillRun(int x, int z, int bottomY, int topY,
                            LiquidType type, bool /*markTerrain*/) {
    std::unique_lock lock(mutex_);
    if (!validColumn(x, z)) return;
    bottomY = std::max(bottomY, 0);
    topY    = std::min(topY, HEIGHT - 1);
    if (bottomY > topY) return;
    if (type == LiquidType::None && !data_) return;

    Data &d = ensureDataUnlocked();
    Column &col = d.columns[x][z];
    PushCtx ctx;

    bool inserted = false;
    const int n = std::min<int>(col.runCount, kMaxRunsPerColumn);
    for (int i = 0; i < n; ++i) {
        const Run r = col.runs[i];
        const int rb = r.bottomY;
        const int rt = r.topY;
        const LiquidType ltype = static_cast<LiquidType>(r.type);
        if (rt < bottomY) {
            ctx.push(rb, rt, ltype, r.mass);
            continue;
        }
        if (rb > topY) {
            if (!inserted && type != LiquidType::None) {
                ctx.push(bottomY, topY, type, kFullMass);
                inserted = true;
            }
            ctx.push(rb, rt, ltype, r.mass);
            continue;
        }
        if (rb < bottomY)
            ctx.push(rb, bottomY - 1, ltype, r.mass);
        if (!inserted && type != LiquidType::None) {
            ctx.push(bottomY, topY, type, kFullMass);
            inserted = true;
        }
        if (rt > topY)
            ctx.push(topY + 1, rt, ltype, r.mass);
    }
    if (!inserted && type != LiquidType::None)
        ctx.push(bottomY, topY, type, kFullMass);

    const uint8_t newCount = static_cast<uint8_t>(std::min(ctx.count, kMaxRunsPerColumn));
    d.totalRuns += static_cast<int>(newCount) - static_cast<int>(col.runCount);
    col.runCount = newCount;
    for (int i = 0; i < col.runCount; ++i)
        col.runs[i] = ctx.out[i];

    if (d.totalRuns <= 0) {
        data_.reset();
    } else if (type != LiquidType::None) {
        updateBoundsAfterWriteUnlocked(bottomY, topY);
    }
}

int LiquidStorage::runCount(int x, int z) const {
    std::shared_lock lock(mutex_);
    if (!data_ || !validColumn(x, z)) return 0;
    return data_->columns[x][z].runCount;
}

LiquidStorage::Column LiquidStorage::column(int x, int z) const {
    std::shared_lock lock(mutex_);
    if (!data_ || !validColumn(x, z)) return Column{};
    return data_->columns[x][z];
}

bool LiquidStorage::hasAny() const {
    std::shared_lock lock(mutex_);
    return data_ && data_->totalRuns > 0;
}

int LiquidStorage::minY() const {
    std::shared_lock lock(mutex_);
    return data_ ? data_->minY : HEIGHT;
}

int LiquidStorage::maxY() const {
    std::shared_lock lock(mutex_);
    return data_ ? data_->maxY : -1;
}

uint64_t LiquidStorage::totalMass() const {
    std::shared_lock lock(mutex_);
    if (!data_) return 0;
    uint64_t sum = 0;
    for (int x = 0; x < SIZE; ++x) {
        for (int z = 0; z < SIZE; ++z) {
            const Column &col = data_->columns[x][z];
            const int n = std::min<int>(col.runCount, kMaxRunsPerColumn);
            for (int i = 0; i < n; ++i) {
                const Run &r = col.runs[i];
                const uint64_t span = static_cast<uint64_t>(r.topY - r.bottomY + 1);
                sum += static_cast<uint64_t>(r.mass) * span;
            }
        }
    }
    return sum;
}

double LiquidStorage::totalVolume() const {
    return static_cast<double>(totalMass()) / static_cast<double>(kFullMass);
}
