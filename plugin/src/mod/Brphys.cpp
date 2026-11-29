// Прототип v0.3.0: удар палкой (креатив) -> блок становится телом; ПКМ слизью -> захват/отпускание.
// Физика: bedrock_rigid (Rapier). Отображение: временная сущность-носитель falling_block (только показ позы).
#include "mod/Brphys.h"

#include "ll/api/coro/CoroTask.h"
#include "ll/api/coro/SleepAwaiter.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerDestroyBlockEvent.h"
#include "ll/api/event/player/PlayerInteractBlockEvent.h"
#include "ll/api/event/player/PlayerUseItemEvent.h"
#include "mc/world/level/dimension/Dimension.h"
#include "ll/api/mod/RegisterHelper.h"
#include "ll/api/service/Bedrock.h"
#include "ll/api/thread/ServerThreadExecutor.h"

#include "mc/deps/nbt/CompoundTag.h"
#include "mc/deps/nbt/ListTag.h"
#include "mc/deps/nbt/FloatTag.h"
#include "mc/deps/nbt/StringTag.h"
#include "mc/legacy/ActorUniqueID.h"
#include "mc/world/level/dimension/DimensionType.h"
#include "mc/deps/core/math/Vec2.h"
#include "mc/world/actor/Actor.h"
#include "mc/world/actor/player/Player.h"
#include "mc/world/item/ItemStack.h"
#include "mc/world/level/BlockSource.h"
#include "mc/world/level/Level.h"
#include "mc/world/level/block/Block.h"
#include "mc/world/level/block/BlockChangeContext.h"

#include "bedrock_rigid.h"

#include <chrono>
#include <set>
#include <unordered_map>
#include <vector>

namespace brphys {

struct Body {
    uint64_t   handle;
    Dimension* dim;
};
static int64_t gTick = 0;
static int64_t gLastToggle = -100;
static ll::event::ListenerPtr gL3;

static BrWorld* gWorld = nullptr;
static std::vector<Body> gBodies;
static std::set<std::tuple<int, int, int>> gStatics;
struct Grab { uint64_t body; float anchor[3]; float dist; };
static std::unordered_map<uint64_t, Grab> gGrabs; // ключ: uniqueId игрока
static std::shared_ptr<bool> gAlive;
static ll::event::ListenerPtr gL1, gL2;
static double gStepMsAvg = 0;

static bool holds(Player& p, char const* name) { return p.getSelectedItem().getTypeName() == name; }

static void addStaticsAround(BlockSource& bs, BlockPos c) {
    for (int x = -6; x <= 6; ++x)
        for (int y = -6; y <= 6; ++y)
            for (int z = -6; z <= 6; ++z) {
                BlockPos p{c.x + x, c.y + y, c.z + z};
                auto     key = std::make_tuple(p.x, p.y, p.z);
                if (gStatics.count(key)) continue;
                if (bs.getBlock(p).isAir()) continue;
                float mn[3] = {(float)p.x, (float)p.y, (float)p.z};
                float mx[3] = {(float)p.x + 1, (float)p.y + 1, (float)p.z + 1};
                br_add_static_box(gWorld, mn, mx);
                gStatics.insert(key);
            }
}

static void spawnBody(Player& pl, BlockPos pos, Block const& block) {
    auto& bs = pl.getDimensionBlockSource();
    addStaticsAround(bs, pos);
    // убрать блок из мира
    auto air = Block::tryGetFromRegistry("minecraft:air");
    if (air) bs.setBlock(pos, *air, 3, nullptr, BlockChangeContext{});
    int32_t cell[3] = {0, 0, 0};
    float   o[3]    = {(float)pos.x, (float)pos.y, (float)pos.z}; // начало тела = угол блока (коллайдер сдвинут на +0.5)
    float   c[3]    = {pos.x + 0.5f, pos.y + 0.5f, pos.z + 0.5f};
    uint64_t h      = br_add_voxel_body(gWorld, cell, 1, 500.0f, o);
    auto  v = pl.getViewVector(1.0f);
    float imp[3] = {v.x * 600.f, v.y * 600.f + 150.f, v.z * 600.f};
    br_strike(gWorld, h, imp, c);
    gBodies.push_back({h, &pl.getDimension()});
    pl.sendMessage("[brphys] тело создано, масса " + std::to_string(br_body_mass(gWorld, h)) + " кг. Красный куб = тело");
}

// проволочный куб из частиц по позе тела (вращение видно полностью)
static void drawBody(Body& b, float const s[13]) {
    auto lvl = ll::service::getLevel();
    if (!lvl || !b.dim) return;
    float qx = s[3], qy = s[4], qz = s[5], qw = s[6];
    auto rot = [&](float x, float y, float z) {
        // v' = v + 2*cross(q.xyz, cross(q.xyz, v) + w*v)
        float tx = 2 * (qy * z - qz * y), ty = 2 * (qz * x - qx * z), tz = 2 * (qx * y - qy * x);
        return Vec3{x + qw * tx + (qy * tz - qz * ty), y + qw * ty + (qz * tx - qx * tz), z + qw * tz + (qx * ty - qy * tx)};
    };
    static const int E[12][2] = {{0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}};
    for (auto const& e : E) {
        for (int k = 0; k < 3; ++k) {
            float t = k / 3.0f;
            float p[3];
            for (int d = 0; d < 3; ++d) {
                float a0 = ((e[0] >> d) & 1), a1 = ((e[1] >> d) & 1);
                p[d] = a0 + (a1 - a0) * t;
            }
            Vec3 r = rot(p[0], p[1], p[2]);
            lvl->spawnParticleEffect("minecraft:redstone_wire_dust_particle", Vec3{s[0] + r.x, s[1] + r.y, s[2] + r.z}, b.dim);
        }
    }
}

static void tickAll() {
    auto lvl = ll::service::getLevel();
    if (!lvl || !gWorld) return;
    // захваты
    for (auto& [pid, g] : gGrabs) {
        auto pl = lvl->getPlayer(ActorUniqueID{(int64_t)pid});
        if (!pl) continue;
        auto  eye = pl->getEyePos();
        auto  v   = pl->getViewVector(1.0f);
        float tgt[3] = {eye.x + v.x * g.dist, eye.y + v.y * g.dist, eye.z + v.z * g.dist};
        br_grab_pull(gWorld, g.body, g.anchor, tgt, 6.0f, 60.0f);
    }
    auto t0 = std::chrono::steady_clock::now();
    br_world_step(gWorld, 1.0f / 20.0f);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    gStepMsAvg = gStepMsAvg * 0.95 + ms * 0.05;
    ++gTick;
    for (auto& b : gBodies) {
        float s[13];
        if (!br_get_state(gWorld, b.handle, s)) continue;
        drawBody(b, s);
        if (gTick % 20 == 0 && !gBodies.empty() && &b == &gBodies.back()) {
            char buf[200];
            snprintf(buf, sizeof buf, "[brphys] поз=(%.2f %.2f %.2f) v=(%.2f %.2f %.2f) спит=%d шаг=%.2fмс", s[0], s[1], s[2], s[7], s[8], s[9], br_body_sleeping(gWorld, b.handle), gStepMsAvg);
            lvl->forEachPlayer([&](Player& p) { p.sendMessage(buf); return true; });
        }
    }
}

bool Brphys::load() { return true; }

bool Brphys::enable() {
    gWorld = br_world_create(0.f, -9.81f, 0.f);
    gAlive = std::make_shared<bool>(true);
    auto& bus = ll::event::EventBus::getInstance();
    gL1 = bus.emplaceListener<ll::event::PlayerDestroyBlockEvent>([](ll::event::PlayerDestroyBlockEvent& e) {
        auto& pl = e.self();
        if (!holds(pl, "minecraft:stick")) return;
        auto& bs  = pl.getDimensionBlockSource();
        auto  pos = e.pos();
        auto& blk = bs.getBlock(pos);
        if (blk.isAir()) return;
        e.cancel();
        spawnBody(pl, pos, blk);
    });
    auto toggle = [](Player& pl) -> bool {
        if (!holds(pl, "minecraft:slime_ball")) return false;
        if (gTick - gLastToggle < 6) return true; // два события за один клик
        gLastToggle = gTick;
        auto pid = (uint64_t)pl.getOrCreateUniqueID().rawID;
        if (gGrabs.erase(pid)) { pl.sendMessage("[brphys] отпущено"); return true; }
        auto  eye = pl.getEyePos();
        auto  v   = pl.getViewVector(1.0f);
        float best = 8.0f; int bi = -1;
        for (size_t i = 0; i < gBodies.size(); ++i) {
            float s[13];
            if (!br_get_state(gWorld, gBodies[i].handle, s)) continue;
            float cx = s[0] + 0.5f, cy = s[1] + 0.5f, cz = s[2] + 0.5f; // грубо: центр у начала тела (без поворота)
            float dx = cx - eye.x, dy = cy - eye.y, dz = cz - eye.z;
            float t = dx * v.x + dy * v.y + dz * v.z;
            if (t < 0) continue;
            float px = dx - v.x * t, py = dy - v.y * t, pz = dz - v.z * t;
            if (px * px + py * py + pz * pz < 1.5f && t < best) { best = t; bi = (int)i; }
        }
        if (bi < 0) { pl.sendMessage("[brphys] тело не найдено перед вами (смотрите на красный куб)"); return true; }
        float s[13];
        br_get_state(gWorld, gBodies[bi].handle, s);
        Grab g{gBodies[bi].handle, {0, 0, 0}, best};
        float pt[3] = {s[0] + 0.5f, s[1] + 0.5f, s[2] + 0.5f};
        br_grab_anchor(gWorld, g.body, pt, g.anchor);
        gGrabs[pid] = g;
        pl.sendMessage("[brphys] захвачено (ПКМ слизью ещё раз — отпустить)");
        return true;
    };
    gL2 = bus.emplaceListener<ll::event::PlayerInteractBlockEvent>([toggle](ll::event::PlayerInteractBlockEvent& e) {
        if (toggle(e.self())) e.cancel();
    });
    gL3 = bus.emplaceListener<ll::event::PlayerUseItemEvent>([toggle](ll::event::PlayerUseItemEvent& e) {
        if (toggle(e.self())) e.cancel();
    });
    auto alive = gAlive;
    ll::coro::keepThis([alive]() -> ll::coro::CoroTask<> {
        auto& ex = ll::thread::ServerThreadExecutor::getDefault();
        while (*alive) {
            co_await ll::coro::SleepAwaiter(std::chrono::milliseconds(50), &ex);
            if (*alive) tickAll();
        }
    }).launch(ll::thread::ServerThreadExecutor::getDefault());
    getSelf().getLogger().info("brphys v0.3.2 enabled: stick=strike, slime_ball=grab (creative)");
    return true;
}

bool Brphys::disable() {
    if (gAlive) *gAlive = false;
    auto& bus = ll::event::EventBus::getInstance();
    bus.removeListener(gL1);
    bus.removeListener(gL2);
    bus.removeListener(gL3);
    if (gWorld) { br_world_destroy(gWorld); gWorld = nullptr; }
    gBodies.clear(); gStatics.clear(); gGrabs.clear();
    return true;
}

Brphys& Brphys::getInstance() {
    static Brphys instance;
    return instance;
}
} // namespace brphys

LL_REGISTER_MOD(brphys::Brphys, brphys::Brphys::getInstance());
