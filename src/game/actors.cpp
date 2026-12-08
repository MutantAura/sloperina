#include "game/actors.hpp"
#include "game/offsets.hpp"

#include <array>

#include "game/env.hpp"
#include "game/link.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {

constexpr u32 kActorMgrRoot = 0x38;
constexpr u32 kNodeLeft = 0x00;
constexpr u32 kNodeRight = 0x08;
constexpr u32 kNodeActor = 0x20;    // entry+0x28 where node is at entry+0x08
constexpr u32 kNodeNextDup = 0x30;  // entry+0x38 duplicate-key chain
constexpr u32 kEntryActor = 0x28;
constexpr u32 kEntryNextDup = 0x38;

constexpr u32 kActorId = 0x18;
constexpr u32 kActorName = 0x20;
constexpr u32 kActorState = 0x2C;
constexpr u32 kActorPackName = 0x260;
constexpr u32 kActorPos = 0x31C;
constexpr u32 kActorPreActor = 0x3D8;

constexpr u32 kStateRunning = 1;
constexpr u32 kStateRunningLast = 3;

constexpr u32 kComponentsDeath = 0x1C0;
constexpr u32 kDeathActor = 0x18;
constexpr u32 kComponentsQuadruped = 0x388;
constexpr u32 kLifeCurrent = 0x1C10;
constexpr u32 kLifeMax = 0x1C18;
constexpr u32 kParamValue = 0x08;
constexpr u32 kLifeInvRing0 = 0x1C28;
constexpr u32 kLifeInvRing1 = 0x1C60;
constexpr u32 kRingCount = 0x10;

constexpr u32 kPreInstanceId = 0x88;
constexpr u32 kPreDynamic = 0xB0;
constexpr u32 kBymlMagic = 0x4259u;
constexpr u32 kBymlDict = 0xC1u;
constexpr u32 kBymlStrings = 0xC2u;
constexpr u32 kBymlString = 0xA0u;
constexpr u32 kBymlMaxEntries = 256u;

constexpr u32 kDeathFallIntoAbyss = 8u;
constexpr u32 kDeleteAsAi = 0u;
constexpr u32 kCreateQueue = 0u;
constexpr u32 kNodeQueue = 1u;
constexpr u32 kHandleMade = 3u;
constexpr u32 kHandleFailed = 4u;
constexpr u8 kCreatePos = 1u;
constexpr u8 kCreateRot = 2u;

constexpr u32 kHorseMgrOwned = 0x80;
constexpr u32 kQuadrupedBits = 0x2E8;
constexpr u32 kQuadrupedCanRodeo = 0x8u;

struct ActorCreateArg {
  f32 pos[3];
  f32 rot[9];
  f32 scale[3];
  u32 pad3c;
  const char* instance_name;
  u8 opt[0x50];
  u8 flags;
  u8 pad[7];
};
static_assert(sizeof(ActorCreateArg) == 0xA0, "ActorCreateArg must be 0xA0 bytes");

template <typename Visitor>
void walk_actor_tree(const GameEnv& env, Visitor&& visit) noexcept {
  if (!env || !env.build->actor_mgr_ptr)
    return;
  auto root = env.main_ptr(env.build->actor_mgr_ptr)
                  .follow()
                  .and_then([](auto mgr) { return mgr.follow(kActorMgrRoot); });
  if (!root.has_value())
    return;

  FixedVec<platform::GamePtr<void>, 64> stack{};
  (void)stack.push_back(*root);
  usize visited = 0;
  while (!stack.empty() && visited < 1024) {
    const auto node = stack.back();
    stack.pop_back();
    ++visited;

    if (auto right = node.follow(kNodeRight); right.has_value())
      (void)stack.push_back(*right);
    if (auto left = node.follow(kNodeLeft); left.has_value())
      (void)stack.push_back(*left);

    if (auto actor = node.follow(kNodeActor); actor.has_value()) {
      if (!visit(*actor))
        return;
    }

    auto dup = node.follow(kNodeNextDup);
    for (int d = 0; d < 16 && dup.has_value(); ++d) {
      if (auto da = dup->follow(kEntryActor); da.has_value()) {
        if (!visit(*da))
          return;
      }
      dup = dup->follow(kEntryNextDup);
    }
  }
}

bool read_actor_info(const GameEnv& env, platform::GamePtr<void> actor, ActorInfo& info) noexcept {
  info = {};
  info.ptr = actor.addr();
  if (auto id = actor.read_at<u32>(kActorId); id.has_value())
    info.id = *id;
  if (auto st = actor.read_at<u32>(kActorState); st.has_value())
    info.state = *st;
  if (auto pos = actor.read_at<Vec3>(kActorPos); pos.has_value())
    info.pos = *pos;

  if (auto name_ptr = actor.follow(kActorName); name_ptr.has_value()) {
    u8 raw[48]{};
    if (env.mem->read_bytes(name_ptr->addr(), std::span<u8>{raw, sizeof(raw) - 1}).has_value()) {
      raw[sizeof(raw) - 1] = 0;
      info.name.assign(reinterpret_cast<const char*>(raw));
    }
  }

  auto comps = actor.follow(off::kActorComponents);
  if (comps.has_value()) {
    if (auto death = comps->follow(kComponentsDeath); death.has_value()) {
      auto owner = death->read_at<uptr>(kDeathActor);
      info.killable = owner.has_value() && *owner == actor.addr();
    }
    if (auto life = comps->follow(off::kCompBase); life.has_value()) {
      bool vt_ok = true;
      if (env.build->vt_life) {
        auto vt = life->read_at<uptr>(0);
        vt_ok = vt.has_value() && *vt == env.main_base + env.build->vt_life;
      }
      if (vt_ok) {
        auto cur = life->follow(kLifeCurrent)
                       .and_then([](auto p) { return p.template read_at<i32>(kParamValue); });
        auto mx = life->follow(kLifeMax)
                      .and_then([](auto p) { return p.template read_at<i32>(kParamValue); });
        if (cur.has_value() && mx.has_value()) {
          info.hp = *cur;
          info.max_hp = *mx;
          info.has_life = true;
        }
        auto c0 = life->read_at<u32>(kLifeInvRing0 + kRingCount);
        auto c1 = life->read_at<u32>(kLifeInvRing1 + kRingCount);
        info.invincible = (c0.has_value() && *c0 > 0) || (c1.has_value() && *c1 > 0);
      }
    }
  }
  return true;
}

bool read_byml_string(const GameEnv& env, uptr table, u32 idx, FixedString<64>& out) noexcept {
  out.clear();
  if ((table & 3u) != 0)
    return false;
  auto head = env.ptr<u32>(table).read();
  if (!head.has_value() || (*head & 0xFFu) != kBymlStrings || idx >= (*head >> 8))
    return false;
  auto off = env.ptr<u32>(table + 4u + 4u * idx).read();
  if (!off.has_value())
    return false;
  const uptr s = table + *off;
  for (usize i = 0; i < 63; ++i) {
    auto ch = env.ptr<char>(s + i).read();
    if (!ch.has_value())
      return false;
    if (*ch == '\0')
      return true;
    out.push_back(*ch);
  }
  return true;
}

// True for actors in the running state band (spawned/updating), false if unreadable.
bool is_running(platform::GamePtr<void> actor) noexcept {
  const auto st = actor.read_at<u32>(kActorState);
  return st.has_value() && *st >= kStateRunning && *st <= kStateRunningLast;
}

bool delete_actor(const GameEnv& env, uptr actor) noexcept {
  return call_game<bool(uptr, u32)>(env.main_base, env.build->actor_delete, actor, kDeleteAsAi);
}

bool is_deletable_name(std::string_view name) noexcept {
  return name.starts_with("Npc_") || name.starts_with("Obj_") || name.starts_with("Item_");
}

bool spawn_request(std::string_view name, Vec3 pos, f32 yaw_degrees, uptr* handle, u32 queue,
                   u32* result) noexcept {
  u32 local_res = ~0u;
  if (result)
    *result = local_res;
  const auto& env = active_env();
  if (!env || name.empty())
    return false;
  auto mgr = env.main_ptr(env.build->actor_create_mgr_ptr).follow();
  if (!mgr.has_value() || !env.mem->is_mapped(mgr->addr(), 0x110, platform::MemPerm::Read))
    return false;

  const f32 a = yaw_degrees * (3.14159265f / 180.0f);
  const f32 s = sinf(a);
  const f32 c = cosf(a);

  ActorCreateArg arg{};
  arg.pos[0] = pos.x;
  arg.pos[1] = pos.y;
  arg.pos[2] = pos.z;
  const f32 rot[9] = {c, 0.0f, s, 0.0f, 1.0f, 0.0f, -s, 0.0f, c};
  memcpy(arg.rot, rot, sizeof(rot));
  arg.instance_name = "";
  arg.flags = kCreatePos | kCreateRot;

  FixedString<64> name_cstr(name);
  const char* the_name = name_cstr.c_str();
  const bool ok = call_game<bool(uptr, const char* const*, const ActorCreateArg*, uptr*, u32, uptr,
                                 uptr, uptr, bool, u32*, uptr*)>(
      env.main_base, env.build->actor_create, mgr->addr(), &the_name, &arg, handle, queue, 0, 0, 0,
      false, &local_res, nullptr);
  if (result)
    *result = local_res;
  platform::log_printf("actors: create request %s at %.2f %.2f %.2f: %s (result %u)",
                       name_cstr.c_str(), static_cast<double>(pos.x), static_cast<double>(pos.y),
                       static_cast<double>(pos.z), ok ? "queued" : "refused",
                       static_cast<unsigned>(local_res));
  return ok;
}

}  // namespace

usize for_each_actor(FnRef<bool(const ActorInfo&)> fn) noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  usize seen = 0;
  walk_actor_tree(env, [&](platform::GamePtr<void> actor) noexcept {
    ActorInfo info{};
    if (!read_actor_info(env, actor, info))
      return true;
    ++seen;
    return fn(info);
  });
  return seen;
}

usize actors_named(std::string_view name, std::span<uptr> out) noexcept {
  const auto& env = active_env();
  if (!env || name.empty() || out.empty())
    return 0;
  usize count = 0;
  walk_actor_tree(env, [&](platform::GamePtr<void> actor) noexcept {
    if (count >= out.size())
      return false;
    if (!is_running(actor))
      return true;
    ActorInfo info{};
    if (read_actor_info(env, actor, info) && info.name.view() == name)
      out[count++] = actor.addr();
    return count < out.size();
  });
  return count;
}

usize actors_near_point(Vec3 center, f32 radius, std::span<ActorNear> out) noexcept {
  const auto& env = active_env();
  if (!env || out.empty() || radius <= 0.0f)
    return 0;
  const f32 r2 = radius * radius;
  usize count = 0;
  walk_actor_tree(env, [&](platform::GamePtr<void> actor) noexcept {
    if (!is_running(actor))
      return true;
    auto pos = actor.read_at<Vec3>(kActorPos);
    if (!pos.has_value())
      return true;
    const Vec3 d = *pos - center;
    const f32 d2 = d.len_sq();
    if (d2 > r2)
      return true;

    ActorInfo info{};
    if (!read_actor_info(env, actor, info))
      return true;
    const ActorNear entry{
        .ptr = actor.addr(),
        .pos = info.pos,
        .distance = __builtin_sqrtf(d2),
        .name = info.name,
        .hp = info.hp,
        .max_hp = info.max_hp,
        .has_life = info.has_life,
    };

    // Insertion-sort by distance into `out`.
    usize ins = count < out.size() ? count : out.size() - 1;
    if (count == out.size() && entry.distance >= out[ins].distance)
      return true;
    if (count < out.size())
      ++count;
    while (ins > 0 && entry.distance < out[ins - 1].distance) {
      out[ins] = out[ins - 1];
      --ins;
    }
    out[ins] = entry;
    return true;
  });
  return count;
}

usize actors_near(f32 radius, std::span<ActorNear> out) noexcept {
  auto pos = link_drawn_pos();
  if (!pos.has_value())
    return 0;
  return actors_near_point(*pos, radius, out);
}

bool actor_read(uptr target, ActorInfo& out) noexcept {
  out = {};
  const auto& env = active_env();
  if (!env || !target)
    return false;
  bool found = false;
  walk_actor_tree(env, [&](platform::GamePtr<void> actor) noexcept {
    if (actor.addr() != target)
      return true;
    found = read_actor_info(env, actor, out);
    return false;
  });
  return found;
}

bool actor_pack_name(uptr actor, FixedString<64>& out) noexcept {
  out.clear();
  const auto& env = active_env();
  if (!env || !actor)
    return false;
  auto name_p = env.ptr(actor).follow(kActorPackName);
  if (!name_p.has_value())
    return false;
  for (usize i = 0; i < 63; ++i) {
    auto ch = name_p->read_at<char>(static_cast<u32>(i));
    if (!ch.has_value()) {
      out.clear();
      return false;
    }
    if (*ch == '\0')
      return !out.empty();
    const bool ok = (*ch >= 'A' && *ch <= 'Z') || (*ch >= 'a' && *ch <= 'z') ||
                    (*ch >= '0' && *ch <= '9') || *ch == '_';
    if (!ok) {
      out.clear();
      return false;
    }
    out.push_back(*ch);
  }
  out.clear();
  return false;
}

std::optional<u64> actor_instance_id(uptr actor) noexcept {
  const auto& env = active_env();
  if (!env || !actor)
    return std::nullopt;
  auto id = env.ptr(actor)
                .follow(kActorPreActor)
                .and_then([](auto pre) { return pre.template read_at<u64>(kPreInstanceId); });
  if (!id.has_value() || *id == 0 || *id == ~0ull || *id == 0xFFFFFFFFull)
    return std::nullopt;
  return *id;
}

uptr actor_find_instance(u64 instance_id) noexcept {
  const auto& env = active_env();
  if (!env || !instance_id)
    return 0;
  uptr found = 0;
  walk_actor_tree(env, [&](platform::GamePtr<void> actor) noexcept {
    if (!is_running(actor))
      return true;
    if (auto id = actor_instance_id(actor.addr()); id.has_value() && *id == instance_id) {
      found = actor.addr();
      return false;
    }
    return true;
  });
  return found;
}

bool actor_layout_string(uptr actor, std::string_view key, FixedString<64>& out) noexcept {
  out.clear();
  const auto& env = active_env();
  if (!env || !actor)
    return false;
  auto pre = env.ptr(actor).follow(kActorPreActor);
  if (!pre.has_value())
    return false;

  auto file = pre->read_at<uptr>(kPreDynamic);
  auto node_off = pre->read_at<u32>(kPreDynamic + 8u);
  auto node_type = pre->read_at<u32>(kPreDynamic + 12u);
  if (!file.has_value() || !node_off.has_value() || !node_type.has_value() || *file == 0 ||
      (*file & 3u) != 0 || *node_type != kBymlDict) {
    return false;
  }
  auto magic = env.ptr<u32>(*file).read();
  auto keys_off = env.ptr<u32>(*file + 4u).read();
  auto strings_off = env.ptr<u32>(*file + 8u).read();
  auto head = env.ptr<u32>(*file + *node_off).read();
  if (!magic.has_value() || (*magic & 0xFFFFu) != kBymlMagic || !keys_off.has_value() ||
      !strings_off.has_value() || !head.has_value() || (*head & 0xFFu) != kBymlDict ||
      (*head >> 8) > kBymlMaxEntries) {
    return false;
  }

  const u32 count = *head >> 8;
  for (u32 i = 0; i < count; ++i) {
    const uptr e = *file + *node_off + 4u + 8u * i;
    auto entry = env.ptr<u32>(e).read();
    auto val = env.ptr<u32>(e + 4u).read();
    if (!entry.has_value() || !val.has_value())
      return false;
    FixedString<64> name;
    if (!read_byml_string(env, *file + *keys_off, *entry & 0xFFFFFFu, name))
      continue;
    if (name.view() != key)
      continue;
    return (*entry >> 24) == kBymlString && read_byml_string(env, *file + *strings_off, *val, out);
  }
  return false;
}

ActorKillResult actor_kill(uptr actor) noexcept {
  const auto& env = active_env();
  if (!env)
    return ActorKillResult::Unknown;
  ActorInfo info{};
  if (!actor_read(actor, info))
    return ActorKillResult::Gone;
  if (actor == link_actor())
    return ActorKillResult::NotAllowed;

  auto death = env.ptr(actor)
                   .follow(off::kActorComponents)
                   .and_then([](auto c) { return c.follow(kComponentsDeath); });
  if (death.has_value()) {
    auto owner = death->read_at<uptr>(kDeathActor);
    if (owner.has_value() && *owner == actor) {
      uptr death_addr = death->addr();
      const bool ok = call_game<bool(uptr*, u32, u32)>(env.main_base, env.build->death_request,
                                                       &death_addr, kDeathFallIntoAbyss, 0u);
      return ok ? ActorKillResult::Death : ActorKillResult::DeathRefused;
    }
  }
  if (!is_deletable_name(info.name.view()))
    return ActorKillResult::NotAllowed;
  return delete_actor(env, actor) ? ActorKillResult::Deleted : ActorKillResult::DeleteRefused;
}

ActorKillResult actor_despawn(uptr actor) noexcept {
  const auto& env = active_env();
  if (!env)
    return ActorKillResult::Unknown;
  ActorInfo info{};
  if (!actor_read(actor, info))
    return ActorKillResult::Gone;
  const std::string_view n = info.name.view();
  if (actor == link_actor() ||
      !(is_deletable_name(n) || n.starts_with("Enemy_") || n.starts_with("Animal_"))) {
    return ActorKillResult::NotAllowed;
  }
  return delete_actor(env, actor) ? ActorKillResult::Deleted : ActorKillResult::DeleteRefused;
}

bool actor_remove(uptr actor) noexcept {
  const auto& env = active_env();
  ActorInfo info{};
  if (!env || !actor_read(actor, info) || actor == link_actor())
    return false;
  return delete_actor(env, actor);
}

bool actor_spawn(std::string_view name, Vec3 pos, f32 yaw_degrees, u32* result) noexcept {
  return spawn_request(name, pos, yaw_degrees, nullptr, kCreateQueue, result);
}

bool actor_spawn_handle(std::string_view name, Vec3 pos, f32 yaw_degrees, uptr& handle,
                        u32* result) noexcept {
  handle = 0;
  const auto& env = active_env();
  if (!env)
    return false;
  if (spawn_request(name, pos, yaw_degrees, &handle, kNodeQueue, result))
    return true;
  if (handle) {
    call_game<void(uptr*)>(env.main_base, env.build->actor_handle_release, &handle);
    handle = 0;
  }
  return false;
}

SpawnPollResult actor_spawn_poll(uptr& handle, uptr& actor_out) noexcept {
  actor_out = 0;
  const auto& env = active_env();
  if (!env || !handle)
    return SpawnPollResult::Failed;
  auto state = env.ptr<u16>(handle).read();
  if (!state.has_value())
    return SpawnPollResult::Failed;
  if (*state == kHandleMade) {
    actor_out = call_game<uptr(uptr*, u32, u32)>(env.main_base, env.build->actor_handle_take,
                                                 &handle, 1u, 0u);
    handle = 0;
    return actor_out ? SpawnPollResult::Made : SpawnPollResult::Failed;
  }
  if (*state == kHandleFailed) {
    call_game<void(uptr*)>(env.main_base, env.build->actor_handle_release, &handle);
    handle = 0;
    return SpawnPollResult::Failed;
  }
  return SpawnPollResult::Waiting;
}

void actor_spawn_cancel(uptr& handle) noexcept {
  const auto& env = active_env();
  if (handle && env)
    call_game<void(uptr*, u32)>(env.main_base, env.build->actor_handle_cancel, &handle, 1u);
  handle = 0;
}

bool actor_own_horse(uptr horse) noexcept {
  const auto& env = active_env();
  ActorInfo info{};
  if (!env || !actor_read(horse, info))
    return false;
  auto scene = env.main_ptr(env.build->scene_mgr_ptr).follow();
  if (!scene.has_value())
    return false;
  const uptr mgr =
      call_game<uptr(uptr)>(env.main_base, env.build->owned_horse_mgr_get, scene->addr());
  if (!mgr || !env.mem->is_mapped(mgr + kHorseMgrOwned, 4, platform::MemPerm::Read))
    return false;
  call_game<void(uptr, uptr)>(env.main_base, env.build->owned_horse_register, mgr, horse);
  auto owned_id = env.ptr<u32>(mgr + kHorseMgrOwned).read();
  return owned_id.has_value() && *owned_id == info.id;
}

bool actor_calm_horse(uptr horse) noexcept {
  const auto& env = active_env();
  if (!env || !horse)
    return false;
  auto quad = env.ptr(horse)
                  .follow(off::kActorComponents)
                  .and_then([](auto c) { return c.follow(kComponentsQuadruped); });
  if (!quad.has_value())
    return false;
  auto bits = quad->read_at<u32>(kQuadrupedBits);
  if (!bits.has_value() || (*bits & kQuadrupedCanRodeo) == 0)
    return false;
  return quad->at_offset<u32>(kQuadrupedBits).write(*bits & ~kQuadrupedCanRodeo).has_value();
}

uptr actor_component(platform::IMemory& mem, uptr actor, u32 comp_off) noexcept {
  const auto aligned = [&](uptr addr) noexcept -> uptr {
    const auto p = mem.read_ptr(addr);
    return (p && *p >= 0x1000u && (*p & 7u) == 0) ? *p : 0;
  };
  if (actor < 0x1000u || (actor & 7u) != 0)
    return 0;
  const uptr comps = aligned(actor + off::kActorComponents);
  return comps ? aligned(comps + comp_off) : 0;
}

}  // namespace gz::game
