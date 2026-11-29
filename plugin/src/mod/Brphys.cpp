// Прототип v0.3.0: удар палкой (креатив) -> блок становится телом; ПКМ слизью -> захват/отпускание.
// Физика: bedrock_rigid (Rapier). Отображение: временная сущность-носитель falling_block (только показ позы).
#include "mod/Brphys.h"

#include "ll/api/coro/CoroTask.h"
#include "ll/api/coro/SleepAwaiter.h"
#include "ll/api/event/EventBus.h"
#include "ll/api/event/player/PlayerDestroyBlockEvent.h"
#include "ll/api/event/player/PlayerInteractBlockEvent.h"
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
    uint64_t handle;
    ActorUniqueID carrier;
    DimensionType dim;
};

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
    float   c[3]    = {pos.x + 0.5f, pos.y + 0.5f, pos.z + 0.5f};
    uint64_t h      = br_add_voxel_body(gWorld, cell, 1, 500.0f, c);
    // удар: импульс по взгляду
    auto  v = pl.getViewVector(1.0f);
    float imp[3] = {v.x * 600.f, v.y * 600.f + 150.f, v.z * 600.f};
    br_strike(gWorld, h, imp, c);
    // носитель-картинка
    CompoundTag tag;
    tag["identifier"] = "minecraft:falling_block";
    auto pp = ListTag{};
    pp.add(std::make_unique<FloatTag>(c[0])); pp.add(std::make_unique<FloatTag>(c[1])); pp.add(std::make_unique<FloatTag>(c[2]));
    tag["Pos"] = std::move(pp);
    tag["FallingBlock"] = block.mSerializationId;
    ActorUniqueID cid{};
    if (auto a = bs.spawnActor(tag)) cid = a->getOrCreateUniqueID();
    gBodies.push_back({h, cid, pl.getDimensionId()});
    pl.sendMessage("[brphys] тело создано, масса " + std::to_string(br_body_mass(gWorld, h)) + " кг");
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
    for (auto& b : gBodies) {
        float s[13];
        if (!br_get_state(gWorld, b.handle, s)) continue;
        if (auto a = lvl->fetchEntity(b.carrier, false)) {
            a->teleport(Vec3{s[0], s[1] - 0.5f, s[2]}, b.dim, Vec2{0, 0});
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
    gL2 = bus.emplaceListener<ll::event::PlayerInteractBlockEvent>([](ll::event::PlayerInteractBlockEvent& e) {
        auto& pl = e.self();
        if (!holds(pl, "minecraft:slime_ball")) return;
        auto pid = (uint64_t)pl.getOrCreateUniqueID().rawID;
        if (gGrabs.erase(pid)) { pl.sendMessage("[brphys] отпущено"); return; }
        // ближайшее тело к лучу взгляда
        auto  eye = pl.getEyePos();
        auto  v   = pl.getViewVector(1.0f);
        float best = 6.0f; int bi = -1;
        for (size_t i = 0; i < gBodies.size(); ++i) {
            float s[13];
            if (!br_get_state(gWorld, gBodies[i].handle, s)) continue;
            float dx = s[0] - eye.x, dy = s[1] - eye.y, dz = s[2] - eye.z;
            float t = dx * v.x + dy * v.y + dz * v.z;
            if (t < 0) continue;
            float px = dx - v.x * t, py = dy - v.y * t, pz = dz - v.z * t;
            float d2 = px * px + py * py + pz * pz;
            if (d2 < 1.0f && t < best) { best = t; bi = (int)i; }
        }
        if (bi < 0) { pl.sendMessage("[brphys] тело не найдено перед вами"); return; }
        float s[13];
        br_get_state(gWorld, gBodies[bi].handle, s);
        Grab g{gBodies[bi].handle, {0, 0, 0}, best};
        br_grab_anchor(gWorld, g.body, s, g.anchor);
        gGrabs[pid] = g;
        e.cancel();
        pl.sendMessage("[brphys] захвачено (ПКМ слизью ещё раз — отпустить)");
    });
    auto alive = gAlive;
    ll::coro::keepThis([alive]() -> ll::coro::CoroTask<> {
        auto& ex = ll::thread::ServerThreadExecutor::getDefault();
        while (*alive) {
            co_await ll::coro::SleepAwaiter(std::chrono::milliseconds(50), &ex);
            if (*alive) tickAll();
        }
    }).launch(ll::thread::ServerThreadExecutor::getDefault());
    getSelf().getLogger().info("brphys v0.3.0 enabled: stick=strike, slime_ball=grab (creative)");
    return true;
}

bool Brphys::disable() {
    if (gAlive) *gAlive = false;
    auto& bus = ll::event::EventBus::getInstance();
    bus.removeListener(gL1);
    bus.removeListener(gL2);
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
