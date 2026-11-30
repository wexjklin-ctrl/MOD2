// lodhz v0.1.0 (этап 1, разведка): ловим загрузку чанков на клиенте и сохраняем упрощённые колонки (высота + верхний блок).
#include "mod/Lodhz.h"

#include "ll/api/memory/Hook.h"
#include "ll/api/memory/Symbol.h"
using namespace ll::literals;
#include "ll/api/mod/RegisterHelper.h"

#include "mc/deps/core/math/Vec3.h"
#include "mc/world/level/BlockPos.h"
#include "mc/world/level/ChunkBlockPos.h"
#include "mc/world/level/ChunkPos.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/chunk/ChunkState.h"
#include "mc/world/level/chunk/LevelChunk.h"

#include <atomic>
#include <map>
#include <set>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace lodhz {

static std::atomic<int> gLoaded{0};
static std::mutex gMtx;
static std::filesystem::path gDir;

static void saveChunk(LevelChunk& c) {
    ChunkPos cp = *c.mPosition;
    int minY = c.mMin->y;
    int maxY = c.mMax->y;
    std::lock_guard lk(gMtx);
    std::filesystem::create_directories(gDir);
    std::ofstream f(gDir / ("c." + std::to_string(cp.x) + "." + std::to_string(cp.z) + ".txt"));
    f << "minY " << minY << " maxY " << maxY << "\n";
    for (int z = 0; z < 16; z += 4) {
        for (int x = 0; x < 16; x += 4) {
            int  wx = cp.x * 16 + x, wz = cp.z * 16 + z;
            int  top = minY;
            std::string name = "air";
            for (int y = maxY - 1; y >= minY; --y) {
                auto& b = c.getBlock(ChunkBlockPos(BlockPos{wx, y, wz}, (short)minY));
                if (!b.isAir()) { top = y; name = b.getTypeName(); break; }
            }
            f << x << " " << z << " " << top << " " << name << "\n";
        }
    }
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    ChunkStateHook, ll::memory::HookPriority::Normal, LevelChunk, "?changeState@LevelChunk@@QEAAXW4ChunkState@@0@Z"_sym, void, ChunkState from, ChunkState to
) {
    origin(from, to);
    {
        static std::map<std::pair<int, int>, int> trans;
        static std::atomic<int> calls{0};
        std::lock_guard lk(gMtx);
        ++trans[{(int)from, (int)to}];
        if (++calls % 25 == 1) {
            std::filesystem::create_directories(gDir);
            std::ofstream t(gDir / "transitions.txt");
            t << "calls " << calls << "\n";
            for (auto& [k, v] : trans) t << (int)k.first << " -> " << k.second << " : " << v << "\n";
        }
    }
    if (to == ChunkState::Loaded) {
        int n = ++gLoaded;
        try { saveChunk(*this); } catch (...) {}
        if (n % 50 == 1) lodhz::Lodhz::getInstance().getSelf().getLogger().info("chunks loaded seen: {}", n);
    }
}


// ---- разведка: какие вызовы реально происходят на клиенте ----
static void writeTrans(int from, int to, char const* tag) {
    static std::map<std::string, int> trans;
    static std::atomic<int> calls{0};
    std::lock_guard lk(gMtx);
    ++trans[std::string(tag) + " " + std::to_string(from) + "->" + std::to_string(to)];
    if (++calls % 25 == 1) {
        std::filesystem::create_directories(gDir);
        std::ofstream t(gDir / "transitions.txt");
        t << "calls " << calls << "\n";
        for (auto& [k, v] : trans) t << k << " : " << v << "\n";
    }
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    TryChangeHook, ll::memory::HookPriority::Normal, LevelChunk, &LevelChunk::tryChangeState, bool, ChunkState from, ChunkState to
) {
    bool r = origin(from, to);
    writeTrans((int)from, (int)to, r ? "try-ok" : "try-fail");
    return r;
}

LL_AUTO_TYPE_INSTANCE_HOOK(
    GetBlockProbe, ll::memory::HookPriority::Normal, LevelChunk, &LevelChunk::getBlock, Block const&, ChunkBlockPos const& pos
) {
    static std::atomic<uint64_t> n{0};
    static std::set<std::pair<int, int>> seen;
    uint64_t k = ++n;
    if ((k & 0x3FFF) == 1) {
        if (gMtx.try_lock()) {
            ChunkPos cp = *this->mPosition;
            seen.insert({cp.x, cp.z});
            try {
                std::filesystem::create_directories(gDir);
                std::ofstream t(gDir / "probe_getblock.txt");
                t << "getBlock calls " << k << " distinct chunks sampled " << seen.size() << "\n";
                for (auto& c : seen) t << c.first << " " << c.second << "\n";
            } catch (...) {}
            gMtx.unlock();
        }
    }
    return origin(pos);
}

bool Lodhz::load() { return true; }
bool Lodhz::enable() {
    gDir = getSelf().getDataDir() / "lod_test";
    try {
        std::filesystem::create_directories(gDir);
        std::ofstream(gDir / "enabled.txt") << "enabled ok\n";
    } catch (...) {}
    getSelf().getLogger().info("lodhz v0.1.2 enabled, out: {}", gDir.string());
    return true;
}
bool Lodhz::disable() { return true; }
Lodhz& Lodhz::getInstance() { static Lodhz i; return i; }
} // namespace lodhz

LL_REGISTER_MOD(lodhz::Lodhz, lodhz::Lodhz::getInstance());
