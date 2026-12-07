#include "game/phive.hpp"

#include <array>

#include "game/env.hpp"
#include "game/link.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "platform/memory.hpp"

namespace gz::game {

namespace {

constexpr usize kMaxSavedBodies = 8;
constexpr u32 kCctVtSetPosition = 0xE8;
constexpr u32 kCctVtSetRotation = 0x110;
constexpr uptr kMainCodeSize = 0x3C80000u;
constexpr i32 kPhiveLayerGround = 0x1A;

struct SavedBody {
  uptr body = 0;
  bool no_hit = false;
};

constinit CctHandles g_owner{};
constinit std::array<SavedBody, kMaxSavedBodies> g_saved{};
constinit usize g_saved_count = 0;
constinit bool g_restore_wait_logged = false;
constinit const CctTestHooks* g_hooks = nullptr;

bool is_finite_bound(f32 v, f32 limit) noexcept { return v > -limit && v < limit; }

bool is_valid_vec(Vec3 v, f32 limit) noexcept {
  return is_finite_bound(v.x, limit) && is_finite_bound(v.y, limit) && is_finite_bound(v.z, limit);
}

bool writable(const GameEnv& env, uptr p, usize size) noexcept {
  return p != 0 && (p & 7u) == 0 && env.mem->is_mapped(p, size, platform::MemPerm::ReadWrite);
}

bool same_cct(const CctHandles& a, const CctHandles& b) noexcept {
  return a.actor == b.actor && a.property == b.property && a.body == b.body;
}

void do_force_no_hit(const GameEnv& env, uptr body, bool enable) noexcept {
  if (g_hooks && g_hooks->force_no_hit) {
    g_hooks->force_no_hit(body, enable);
    return;
  }
  call_game<void(uptr, bool)>(env.main_base, env.build->cct_force_no_hit, body, enable);
}

void do_set_position(const GameEnv& env, uptr prop, const Vec3* pos) noexcept {
  if (g_hooks && g_hooks->set_position) {
    g_hooks->set_position(prop, pos);
    return;
  }
  call_game<void(uptr, const Vec3*)>(env.main_base, env.build->cct_set_position, prop, pos);
}

void do_set_velocity(const GameEnv& env, uptr body, const Vec3* vel) noexcept {
  if (g_hooks && g_hooks->set_velocity) {
    g_hooks->set_velocity(body, vel);
    return;
  }
  call_game<void(uptr, const Vec3*)>(env.main_base, env.build->cct_set_velocity, body, vel);
}

bool resolve_cct(CctHandles& out) noexcept {
  const auto& env = active_env();
  if (!env)
    return false;
  const uptr actor = link_actor();
  if (!actor)
    return false;

  auto cur = env.ptr(actor);
  constexpr std::array<u32, 5> kChain = {0x270u, 0x50u, 0x20u, 0x10u, 0x08u};
  for (u32 off : kChain) {
    auto next_p = cur.follow(off);
    if (!next_p.has_value())
      return false;
    cur = *next_p;
  }
  const uptr prop = cur.addr();
  auto body_p = cur.follow(0x20u);
  if (!body_p.has_value())
    return false;
  const uptr body = body_p->addr();

  if (!writable(env, prop, 0x60) || !writable(env, body, 0x320))
    return false;
  auto prop_vt = env.ptr<uptr>(prop).read();
  auto body_vt = env.ptr<uptr>(body).read();
  if (!prop_vt.has_value() || *prop_vt != env.main_base + env.build->vt_cct_property ||
      !body_vt.has_value() || *body_vt != env.main_base + env.build->vt_cct_body) {
    return false;
  }

  // Validate attached-body lists before trusting the controller.
  auto lists = env.ptr(prop).follow(0x58u);
  if (!lists.has_value() || !writable(env, lists->addr(), 0x60))
    return false;
  for (u32 off = 0x10; off <= 0x50; off += 0x10) {
    auto count = lists->read_at<u32>(off);
    if (!count.has_value() || *count > 128u)
      return false;
    if (*count == 0)
      continue;
    auto entries = lists->follow(off + 8u);
    if (!entries.has_value() ||
        !env.mem->is_mapped(entries->addr(), static_cast<usize>(*count) * sizeof(uptr),
                            platform::MemPerm::Read)) {
      return false;
    }
    const usize elem_sz = (off == 0x10) ? 0x320u : 0x38u;
    for (u32 i = 0; i < *count; ++i) {
      auto ep = entries->follow(i * sizeof(uptr));
      if (!ep.has_value() || !writable(env, ep->addr(), elem_sz))
        return false;
    }
  }

  if (auto pending = env.ptr(body).follow(0x60u); pending.has_value()) {
    if (!writable(env, pending->addr(), 0x108))
      return false;
  }

  out = CctHandles{actor, prop, body};
  return true;
}

bool body_no_hit(const GameEnv& env, uptr body) noexcept {
  if (auto pending = env.ptr(body).follow(0x60u); pending.has_value()) {
    auto pflags = pending->read_at<u64>(0x100u);
    if (pflags.has_value() && (*pflags & (1ull << 19)) != 0) {
      auto queued = pending->read_at<u32>(0xF8u);
      return queued.has_value() && (*queued & 1u) != 0;
    }
  }
  auto flags = env.ptr(body).read_at<u64>(0x70u);
  return flags.has_value() && (*flags & (1ull << 11)) != 0;
}

usize attached_bodies(const GameEnv& env, uptr prop, std::span<uptr> out) noexcept {
  auto lists = env.ptr(prop).follow(0x58u);
  if (!lists.has_value())
    return 0;
  auto count = lists->read_at<u32>(0x10u);
  auto entries = lists->follow(0x18u);
  if (!count.has_value() || !entries.has_value())
    return 0;
  usize n = 0;
  for (u32 i = 0; i < *count && n < out.size(); ++i) {
    if (auto b = entries->follow(i * sizeof(uptr)); b.has_value())
      out[n++] = b->addr();
  }
  return n;
}

bool body_switched(const CctHandles& current) noexcept {
  return g_owner.body != 0 && current.actor == g_owner.actor &&
         current.property == g_owner.property && current.body != g_owner.body;
}

void follow_body(const GameEnv& env, const CctHandles& current) noexcept {
  platform::log_printf("levitate: controller body %#lx -> %#lx (another stance), collision bypass follows",
                       static_cast<unsigned long>(g_owner.body),
                       static_cast<unsigned long>(current.body));
  g_owner = current;
  if (!body_no_hit(env, g_owner.body))
    do_force_no_hit(env, g_owner.body, true);
}

using SetRotationFn = void (*)(uptr, const f32*);

SetRotationFn resolve_rotation_setter(const GameEnv& env) noexcept {
  const uptr vtable = env.main_base + env.build->vt_cct_property;
  auto pos_slot = env.ptr<uptr>(vtable + kCctVtSetPosition).read();
  if (!pos_slot.has_value() || *pos_slot != env.main_base + env.build->cct_set_position)
    return nullptr;
  auto rot_slot = env.ptr<uptr>(vtable + kCctVtSetRotation).read();
  if (!rot_slot.has_value() || *rot_slot <= env.main_base ||
      *rot_slot - env.main_base >= kMainCodeSize) {
    return nullptr;
  }
  return reinterpret_cast<SetRotationFn>(*rot_slot);
}

}  // namespace

void cct_set_test_hooks(const CctTestHooks* hooks) noexcept { g_hooks = hooks; }

void cct_reset_state_for_test() noexcept {
  g_owner = {};
  g_saved = {};
  g_saved_count = 0;
  g_restore_wait_logged = false;
}

std::optional<CctHandles> link_cct() noexcept {
  CctHandles out{};
  if (!resolve_cct(out))
    return std::nullopt;
  return out;
}

bool cct_set_position(const CctHandles& cct, Vec3 pos) noexcept {
  const auto& env = active_env();
  if (!cct.property || !env || !is_valid_vec(pos, 100000.0f))
    return false;
  do_set_position(env, cct.property, &pos);
  return true;
}

bool cct_set_velocity(const CctHandles& cct, Vec3 vel) noexcept {
  const auto& env = active_env();
  if (!cct.body || !env || !is_valid_vec(vel, 10000.0f))
    return false;
  do_set_velocity(env, cct.body, &vel);
  return true;
}

bool cct_force_no_hit(const CctHandles& cct, bool enable) noexcept {
  const auto& env = active_env();
  if (!cct.body || !env)
    return false;
  do_force_no_hit(env, cct.body, enable);
  return true;
}

uptr phive_world_ptr(u32 world_idx) noexcept {
  const auto& env = active_env();
  if (!env || world_idx > 1u)
    return 0;
  auto world = env.main_ptr(env.build->phive_mgr_ptr)
                   .follow()
                   .and_then([](auto h) { return h.follow(); })
                   .and_then([](auto mgr) { return mgr.follow(0xC0u); })
                   .and_then([&](auto pw) {
                     return pw.follow(0xC8u + static_cast<u32>(world_idx) * sizeof(uptr));
                   })
                   .and_then([](auto wrap) { return wrap.follow(0xE0u); });
  return world.has_value() ? world->addr() : 0;
}

uptr phive_hknp_body_at(uptr world, u32 body_idx) noexcept {
  const auto& env = active_env();
  if (!env || !world)
    return 0;
  auto wp = env.ptr(world);
  auto cap = wp.read_at<u32>(0x130u);
  if (!cap.has_value() || body_idx >= *cap)
    return 0;
  auto block = wp.follow(0x48u).and_then(
      [&](auto blocks) { return blocks.follow((body_idx / 42u) * sizeof(uptr)); });
  if (!block.has_value())
    return 0;
  return block->addr() + static_cast<usize>(body_idx % 42u) * 0xC0u;
}

uptr phive_hknp_motion_at(uptr world, u32 motion_id) noexcept {
  const auto& env = active_env();
  if (!env || !world || motion_id == 0 || motion_id >= 0x7FFFFFFFu)
    return 0;
  auto wp = env.ptr(world);
  auto cap = wp.read_at<u32>(0x798u);
  if (!cap.has_value() || static_cast<i32>(*cap) <= 0 || motion_id >= *cap)
    return 0;
  auto block = wp.follow(0x708u).and_then(
      [&](auto blocks) { return blocks.follow((motion_id >> 6) * sizeof(uptr)); });
  if (!block.has_value())
    return 0;
  return block->addr() + static_cast<usize>(motion_id & 0x3Fu) * 0x80u;
}

uptr cct_motion_record() noexcept {
  const auto& env = active_env();
  if (!env)
    return 0;
  const uptr actor = link_actor();
  if (!actor)
    return 0;

  auto cur = env.ptr(actor);
  constexpr std::array<u32, 5> kChain = {0x270u, 0x50u, 0x20u, 0x10u, 0x08u};
  for (u32 off : kChain) {
    auto next_p = cur.follow(off);
    if (!next_p.has_value())
      return 0;
    cur = *next_p;
  }
  auto body = cur.follow(0x20u);
  if (!body.has_value() || (body->addr() & 7u) != 0)
    return 0;
  if (cur.read_at<uptr>(0).value_or(0) != env.main_base + env.build->vt_cct_property ||
      body->read_at<uptr>(0).value_or(0) != env.main_base + env.build->vt_cct_body) {
    return 0;
  }

  auto flags = body->read_at<u64>(0x70u);
  auto raw_id = body->follow(0x78u).and_then([](auto h) { return h.template read_at<u64>(8u); });
  if (!flags.has_value() || !raw_id.has_value() || *raw_id == ~0ull)
    return 0;
  const u32 world_idx = static_cast<u32>((*flags >> 5) & 1u);
  const u32 body_id = static_cast<u32>(*raw_id);
  const u32 body_idx = body_id & 0xFFFFFFu;
  if (body_idx == 0xFFFFFFu)
    return 0;

  const uptr world = phive_world_ptr(world_idx);
  const uptr hknp_body = phive_hknp_body_at(world, body_idx);
  if (!hknp_body || env.ptr(hknp_body).read_at<uptr>(0xB8u).value_or(0) != body->addr())
    return 0;

  auto motion_id = env.ptr(hknp_body).read_at<u32>(0x80u);
  if (!motion_id.has_value())
    return 0;
  const uptr hknp_motion = phive_hknp_motion_at(world, *motion_id);
  if (!hknp_motion || env.ptr(hknp_motion).read_at<u32>(0x60u).value_or(0) != body_id)
    return 0;

  const uptr record = hknp_motion + 0x10u;
  return writable(env, record, 0x48) ? record : 0;
}

std::optional<Vec3> cct_velocity(uptr expected_actor) noexcept {
  const auto& env = active_env();
  CctHandles cur{};
  if (!expected_actor || !env || !resolve_cct(cur) || cur.actor != expected_actor)
    return std::nullopt;
  auto v = env.ptr(cur.body).read_at<Vec3>(0xE0u);
  if (!v.has_value() || !is_valid_vec(*v, 10000.0f))
    return std::nullopt;
  return *v;
}

bool cct_set_velocity(uptr expected_actor, Vec3 vel) noexcept {
  const auto& env = active_env();
  CctHandles cur{};
  if (!expected_actor || !env || !is_valid_vec(vel, 10000.0f) || !resolve_cct(cur) ||
      cur.actor != expected_actor) {
    return false;
  }
  do_set_velocity(env, cur.body, &vel);
  return true;
}

bool cct_set_vertical_velocity(uptr expected_actor, f32 y) noexcept {
  const auto& env = active_env();
  CctHandles cur{};
  if (!expected_actor || !env || !is_finite_bound(y, 10000.0f) || !resolve_cct(cur) ||
      cur.actor != expected_actor) {
    return false;
  }
  auto v = env.ptr(cur.body).read_at<Vec3>(0xE0u);
  if (!v.has_value() || !is_finite_bound(v->x, 10000.0f) || !is_finite_bound(v->z, 10000.0f))
    return false;
  v->y = y;
  do_set_velocity(env, cur.body, &*v);
  return true;
}

bool cct_reset_vertical_velocity(uptr expected_actor) noexcept {
  return cct_set_vertical_velocity(expected_actor, 0.0f);
}

std::optional<Vec3> cct_body_velocity(uptr body) noexcept {
  const auto& env = active_env();
  if (!env || !writable(env, body, 0x320))
    return std::nullopt;
  auto vt = env.ptr<uptr>(body).read();
  if (!vt.has_value())
    return std::nullopt;
  const bool ok_vt = (*vt == env.main_base + env.build->vt_cct_body) ||
                     (*vt == env.main_base + env.build->vt_rigid_body);
  if (!ok_vt)
    return std::nullopt;

  Vec3 v{};
  if (auto pending = env.ptr(body).follow(0x60u); pending.has_value()) {
    if (!writable(env, pending->addr(), 0x108))
      return std::nullopt;
    auto pflags = pending->read_at<u64>(0x100u);
    if (pflags.has_value() && (*pflags & (1ull << 7)) != 0) {
      auto qv = pending->read_at<Vec3>(0x3Cu);
      if (!qv.has_value() || !is_valid_vec(*qv, 10000.0f))
        return std::nullopt;
      return *qv;
    }
  }
  auto av = env.ptr(body).read_at<Vec3>(0xE0u);
  if (!av.has_value() || !is_valid_vec(*av, 10000.0f))
    return std::nullopt;
  v = *av;
  return v;
}

bool cct_body_add_vertical_velocity(uptr body, f32 dy, Vec3* before) noexcept {
  const auto& env = active_env();
  if (!env || !is_finite_bound(dy, 10000.0f))
    return false;
  auto v = cct_body_velocity(body);
  if (!v.has_value())
    return false;
  if (before)
    *before = *v;
  v->y += dy;
  do_set_velocity(env, body, &*v);
  return true;
}

std::optional<bool> cct_on_ground(uptr expected_actor) noexcept {
  const auto& env = active_env();
  CctHandles cur{};
  if (!expected_actor || !env || !resolve_cct(cur) || cur.actor != expected_actor)
    return std::nullopt;
  auto results = env.ptr(cur.property).follow(0x48u);
  if (!results.has_value())
    return std::nullopt;
  auto slot = results->read_at<u32>(0x58u);
  if (!slot.has_value() || *slot >= 3u)
    return std::nullopt;
  auto state = results->follow(0x40u + *slot * 8u)
                   .and_then([](auto res) { return res.template read_at<u32>(0x10u); });
  if (!state.has_value())
    return std::nullopt;
  return *state == 0u;
}

bool cct_clear_fall_distance(uptr expected_actor) noexcept {
  const auto& env = active_env();
  const uptr actor = link_actor();
  if (!expected_actor || !env || actor != expected_actor)
    return false;
  auto comps = env.ptr(actor).follow(0x270u);
  if (!comps.has_value())
    return false;
  auto player = comps->follow(0x358u);
  auto base = comps->follow(0x2B8u);
  if (!player.has_value() || !base.has_value() || !writable(env, player->addr(), 0x1910) ||
      !writable(env, base->addr(), 0x18A0)) {
    return false;
  }
  if (player->read_at<uptr>(0x18u).value_or(0) != actor ||
      base->read_at<uptr>(0x1340u).value_or(0) != actor) {
    return false;
  }
  auto y = env.ptr(actor).read_at<f32>(0x320u);
  if (!y.has_value() || !is_finite_bound(*y, 100000.0f))
    return false;
  (void)player->at_offset<f32>(0x18D4u).write(*y);
  (void)player->at_offset<f32>(0x18E0u).write(*y);
  (void)player->at_offset<f32>(0x190Cu).write(0.0f);
  (void)base->at_offset<f32>(0x1898u).write(*y);
  (void)base->at_offset<f32>(0x189Cu).write(0.0f);
  return true;
}

bool cct_noclip_active() noexcept { return g_owner.body != 0; }

bool cct_noclip_begin() noexcept {
  const auto& env = active_env();
  CctHandles cur{};
  if (!env || !resolve_cct(cur))
    return false;
  if (g_owner.body != 0) {
    if (body_switched(cur))
      follow_body(env, cur);
    return same_cct(g_owner, cur);
  }
  std::array<uptr, kMaxSavedBodies> bodies{};
  g_saved_count = attached_bodies(env, cur.property, bodies);
  const bool original = body_no_hit(env, cur.body);
  for (usize i = 0; i < g_saved_count; ++i)
    g_saved[i] = SavedBody{bodies[i], body_no_hit(env, bodies[i])};
  g_owner = cur;
  g_restore_wait_logged = false;
  if (!original)
    do_force_no_hit(env, g_owner.body, true);
  platform::log_printf("levitate: controller %#lx, body %#lx of %u, collision bypass on (was %d)",
                       static_cast<unsigned long>(g_owner.property),
                       static_cast<unsigned long>(g_owner.body),
                       static_cast<unsigned>(g_saved_count), original ? 1 : 0);
  return true;
}

bool cct_noclip_move(Vec3 position) noexcept {
  const auto& env = active_env();
  CctHandles cur{};
  if (!env || g_owner.body == 0 || !resolve_cct(cur))
    return false;
  if (body_switched(cur))
    follow_body(env, cur);
  if (!same_cct(g_owner, cur) || !is_valid_vec(position, 100000.0f))
    return false;
  if (!body_no_hit(env, g_owner.body))
    do_force_no_hit(env, g_owner.body, true);
  do_set_position(env, g_owner.property, &position);
  return true;
}

bool cct_teleport(Vec3 position, const std::array<f32, 9>* rotation) noexcept {
  const auto& env = active_env();
  CctHandles cur{};
  if (!env || !resolve_cct(cur) || !is_valid_vec(position, 100000.0f))
    return false;
  do_set_position(env, cur.property, &position);
  if (rotation) {
    if (g_hooks && g_hooks->set_rotation) {
      g_hooks->set_rotation(cur.property, rotation->data());
    } else if (auto fn = resolve_rotation_setter(env)) {
      fn(cur.property, rotation->data());
    }
  }
  (void)cct_reset_vertical_velocity(cur.actor);
  return true;
}

void cct_noclip_end() noexcept {
  if (g_owner.body == 0)
    return;
  const auto& env = active_env();
  CctHandles cur{};
  if (!env || !resolve_cct(cur)) {
    if (!g_restore_wait_logged)
      platform::log_printf("levitate: controller unavailable; collision restore pending");
    g_restore_wait_logged = true;
    return;
  }
  if (cur.actor == g_owner.actor && cur.property == g_owner.property) {
    std::array<uptr, kMaxSavedBodies> bodies{};
    const usize n = attached_bodies(env, cur.property, bodies);
    usize restored = 0;
    for (int pass = 0; pass < 2; ++pass) {
      for (usize i = 0; i < g_saved_count; ++i) {
        for (usize j = 0; j < n; ++j) {
          if (bodies[j] == g_saved[i].body && body_no_hit(env, g_saved[i].body) != g_saved[i].no_hit) {
            do_force_no_hit(env, g_saved[i].body, g_saved[i].no_hit);
            ++restored;
          }
        }
      }
    }
    platform::log_printf("levitate: collision bypass off, %u bod%s restored",
                         static_cast<unsigned>(restored), restored == 1 ? "y" : "ies");
  } else {
    platform::log_printf("levitate: controller changed/unavailable; skipped stale collision restore");
  }
  g_owner = {};
  g_saved_count = 0;
}

bool phive_raycast_ready() noexcept {
  const auto& env = active_env();
  if (!env)
    return false;
  auto ready = env.main_ptr(env.build->phive_mgr_ptr)
                   .follow()
                   .and_then([](auto h) { return h.follow(); })
                   .and_then([](auto mgr) { return mgr.follow(0x18u); })
                   .and_then([](auto sub) { return sub.follow(0x48u); });
  return ready.has_value();
}

std::optional<RaycastHit> phive_ground_cast(Vec3 from, Vec3 to) noexcept {
  const auto& env = active_env();
  if (!env || !phive_raycast_ready())
    return std::nullopt;

  alignas(8) std::array<u8, 0x180> hit{};
  const uptr vt_hit = env.main_base + env.build->vt_raycast_hit;
  const f32 neg_one = -1.0f;
  const uptr filter_ptr = reinterpret_cast<uptr>(hit.data() + 0x128);
  const u32 one = 1u;
  const uptr vt_filter = env.main_base + env.build->vt_raycast_filter;
  const u32 three = 3u;
  const u64 mask_a = 0x003FFFFFull;
  const u64 mask_b = 0x07FFFFFFEEFFFFFFull;
  const u64 one64 = 1ull;

  memcpy(hit.data() + 0x000, &vt_hit, sizeof(vt_hit));
  memcpy(hit.data() + 0x03C, &neg_one, sizeof(neg_one));
  memcpy(hit.data() + 0x060, &filter_ptr, sizeof(filter_ptr));
  memcpy(hit.data() + 0x090, &one, sizeof(one));
  memcpy(hit.data() + 0x114, &one, sizeof(one));
  memcpy(hit.data() + 0x128, &vt_filter, sizeof(vt_filter));
  memcpy(hit.data() + 0x130, &three, sizeof(three));
  memcpy(hit.data() + 0x138, &mask_a, sizeof(mask_a));
  memcpy(hit.data() + 0x140, &mask_b, sizeof(mask_b));
  memcpy(hit.data() + 0x148, &mask_a, sizeof(mask_a));
  memcpy(hit.data() + 0x150, &mask_b, sizeof(mask_b));
  memcpy(hit.data() + 0x158, &one64, sizeof(one64));

  const std::array<f32, 3> f_arr{from.x, from.y, from.z};
  const std::array<f32, 3> t_arr{to.x, to.y, to.z};
  const bool ok = call_game<bool(const f32*, const f32*, void*, const void*, i32, i32)>(
      env.main_base, env.build->phive_raycast, f_arr.data(), t_arr.data(), hit.data(), nullptr,
      kPhiveLayerGround, 0);
  if (!ok)
    return std::nullopt;

  RaycastHit res{};
  memcpy(&res.pos, hit.data() + 0x24, sizeof(Vec3));
  memcpy(&res.normal, hit.data() + 0x30, sizeof(Vec3));
  return res;
}

}  // namespace gz::game
