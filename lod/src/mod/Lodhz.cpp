// lodhz v0.2.0: клиент собирает упрощённые колонки (высота + верхний блок) из загруженных чанков
// и хранит их в регионах 32x32 чанков в папке данных мода (отдельно по измерению).
#include "mod/Lodhz.h"

#include "ll/api/memory/Hook.h"
#include "ll/api/mod/RegisterHelper.h"

#include "mc/world/level/BlockPos.h"
#include "mc/world/level/ChunkBlockPos.h"
#include "mc/world/level/ChunkPos.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/chunk/ChunkState.h"
#include "mc/world/level/chunk/LevelChunk.h"
#include "mc/world/level/dimension/Dimension.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <tuple>
#include <vector>

namespace lodhz {

struct Col { int16_t y; uint16_t blk; };           // верхняя высота (мировая) и индекс блока в палитре
struct Region {
    std::vector<Col>      cols;                    // 1024 чанка * 256 колонок
    std::vector<uint8_t>  has;                     // 1024 флага
    bool                  dirty = false;
    Region() : cols(1024 * 256), has(1024, 0) {}
};

static std::mutex gMtx;
static std::filesystem::path gDir;
static std::map<std::tuple<int, int, int>, Region> gRegions; // dim, rx, rz
static std::map<std::string, uint16_t> gPalette;
static std::vector<std::string> gPaletteList;
static std::atomic<int> gSaved{0};
static std::chrono::steady_clock::time_point gLastFlush = std::chrono::steady_clock::now();

static uint16_t paletteId(std::string const& n) {
    auto it = gPalette.find(n);
    if (it != gPalette.end()) return it->second;
    uint16_t id = (uint16_t)gPaletteList.size();
    gPalette[n] = id;
    gPaletteList.push_back(n);
    return id;
}

static void flush() {
    std::filesystem::create_directories(gDir);
    {
        std::ofstream p(gDir / "palette.txt");
        for (auto& n : gPaletteList) p << n << "\n";
    }
    for (auto& [k, r] : gRegions) {
        if (!r.dirty) continue;
        auto [d, rx, rz] = k;
        auto dir = gDir / ("dim" + std::to_string(d));
        std::filesystem::create_directories(dir);
        std::ofstream f(dir / ("r." + std::to_string(rx) + "." + std::to_string(rz) + ".bin"), std::ios::binary);
        f.write((char const*)r.has.data(), (std::streamsize)r.has.size());
        f.write((char const*)r.cols.data(), (std::streamsize)(r.cols.size() * sizeof(Col)));
        r.dirty = false;
    }
    std::ofstream st(gDir / "stats.txt");
    st << "chunks_saved " << gSaved << "\nregions " << gRegions.size() << "\npalette " << gPaletteList.size() << "\n";
}

static int floorDiv(int a, int b) { int q = a / b; return (a % b != 0 && ((a < 0) != (b < 0))) ? q - 1 : q; }

static void captureChunk(LevelChunk& c) {
    ChunkPos cp   = *c.mPosition;
    int      minY = c.mMin->y, maxY = c.mMax->y;
    int      dim  = (int)c.mDimension->getDimensionId().id;
    int      rx = floorDiv(cp.x, 32), rz = floorDiv(cp.z, 32);
    int      lx = cp.x - rx * 32, lz = cp.z - rz * 32;
    std::lock_guard lk(gMtx);
    auto& reg = gRegions[{dim, rx, rz}];
    size_t base = (size_t)(lz * 32 + lx) * 256;
    for (int z = 0; z < 16; ++z) {
        for (int x = 0; x < 16; ++x) {
            int wx = cp.x * 16 + x, wz = cp.z * 16 + z;
            auto start = ChunkBlockPos(BlockPos{wx, maxY - 1, wz}, (short)minY);
            auto h     = c.getAboveTopSolidBlock(start, true, true, true);
            int  top   = (int)*h.mVal + minY; // первый свободный блок над поверхностью
            int  by    = top - 1;
            if (by < minY) by = minY;
            auto& b = c.getBlock(ChunkBlockPos(BlockPos{wx, by, wz}, (short)minY));
            reg.cols[base + (size_t)(z * 16 + x)] = Col{(int16_t)by, paletteId(b.getTypeName())};
        }
    }
    reg.has[(size_t)(lz * 32 + lx)] = 1;
    reg.dirty = true;
    ++gSaved;
    auto now = std::chrono::steady_clock::now();
    if (now - gLastFlush > std::chrono::seconds(10)) { gLastFlush = now; flush(); }
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    TryChangeHook, ll::memory::HookPriority::Normal, LevelChunk, &LevelChunk::tryChangeState, bool, ChunkState from, ChunkState to
) {
    bool r = origin(from, to);
    if (r && to == ChunkState::Loaded) {
        try { captureChunk(*this); } catch (...) {}
    }
    return r;
}

bool Lodhz::load() { return true; }
bool Lodhz::enable() {
    gDir = getSelf().getDataDir() / "lod";
    std::filesystem::create_directories(gDir);
    getSelf().getLogger().info("lodhz v0.2.0 enabled, out: {}", gDir.string());
    return true;
}
bool Lodhz::disable() {
    std::lock_guard lk(gMtx);
    try { flush(); } catch (...) {}
    return true;
}
Lodhz& Lodhz::getInstance() { static Lodhz i; return i; }
} // namespace lodhz

LL_REGISTER_MOD(lodhz::Lodhz, lodhz::Lodhz::getInstance());
