#include "features/saves/memfile.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

#include "core/math.hpp"
#include "game/actors.hpp"
#include "game/camera.hpp"
#include "game/env.hpp"
#include "game/link.hpp"
#include "game/offsets.hpp"
#include "platform/log.hpp"

namespace gz::features {

namespace {

constexpr u32 kCameraBegin = 0x450u;
constexpr u32 kCameraTurnOff = 0x7F0u;  // from the camera state
constexpr u32 kCameraViewBytes = 0x28u;
constexpr f32 kCameraTurnedDeg = 5.0f;
constexpr uptr kMainVtableMax = 0x6000000u;
constexpr uptr kActionWindow = 0x800000u;
constexpr f32 kDrawnNear = 0.05f;

// The view (eye, look-at...) is kept in five places; the saved one goes into each.
constexpr std::array<u16, 5> kCameraViews = {{0x450, 0x478, 0x4A0, 0x4C8, 0x4F0}};
struct Span16 {
  u16 offset, size;
};
// The orbit around the followed actor: angles, distance and their targets.
constexpr std::array<Span16, 9> kCameraOrbit = {{
    {0x868, 0x30}, {0x898, 8}, {0x8A0, 4}, {0x8A4, 8}, {0x8AC, 4}, {0x8BC, 8}, {0x8C4, 4},
    {0x90C, 4}, {0x910, 4},
}};
struct Range16 {
  u16 begin, end;
};
constexpr std::array<Range16, 2> kCompHeadRanges = {{{0x130, 0x1B4}, {0x208, 0x2F0}}};
constexpr std::array<Range16, 3> kActionRanges = {{{0x14C, 0x170}, {0x188, 0x1A8}, {0x1C4, 0x1C8}}};

bool aligned(uptr p) noexcept { return p && (p & 7u) == 0; }

uptr rd_ptr(platform::IMemory& mem, uptr addr) noexcept {
  const auto v = mem.read_ptr(addr);
  return v ? *v : 0;
}

bool plain_float(f32 f) noexcept {
  const f32 a = f < 0.0f ? -f : f;
  return f == f && (a == 0.0f || (a > 1e-4f && a < 1e6f));
}

// Writes each word of src[begin, end) to dst + offset where both it and the word there are plain
// floats (pointers, flags and handles are left as they are).
void copy_plain_floats(platform::IMemory& mem, uptr dst, std::span<const u8> src, u32 begin,
                       u32 end) noexcept {
  for (u32 o = begin; o + 4 <= end && o + 4 <= src.size(); o += 4) {
    f32 want = 0.0f;
    std::memcpy(&want, src.data() + o, 4);
    const auto cur = mem.read<f32>(dst + o);
    if (cur && plain_float(want) && plain_float(*cur))
      (void)mem.write<f32>(dst + o, want);
  }
}

// The actor an actor handle names, or 0 when the handle is stale.
uptr handle_actor(platform::IMemory& mem, uptr handle) noexcept {
  if (!mem.is_mapped(handle, 0x14, platform::MemPerm::Read))
    return 0;
  const auto id = mem.read<u32>(handle + 0x10);
  if (!id || *id == 0xFFFFFFFFu)
    return 0;
  const uptr entry = rd_ptr(mem, handle + 8);
  if (!aligned(entry) || !mem.is_mapped(entry, 0x4C, platform::MemPerm::Read))
    return 0;
  const auto entry_id = mem.read<u32>(entry + 0x48);
  if (!entry_id || *entry_id != *id)
    return 0;
  return rd_ptr(mem, entry + 0x40);
}

uptr camera_component(const game::GameEnv& env, uptr actor) noexcept {
  if (!aligned(actor))
    return 0;
  const uptr comp = game::actor_component(*env.mem, actor, game::off::kPlayerCameraComponent);
  const usize state_span = game::off::kPlayerCameraState + kCameraBegin + kCameraBytes;
  const usize need = std::max<usize>(state_span, kCameraCompHead);
  if (!aligned(comp) || !env.mem->is_mapped(comp, need, platform::MemPerm::ReadWrite))
    return 0;
  const uptr vt = rd_ptr(*env.mem, comp);
  if (vt < env.main_base || vt - env.main_base >= kMainVtableMax)
    return 0;
  return comp;
}

// The player camera's component: the camera holder's actor's, else Link's.
uptr resolve_camera(const game::GameEnv& env, uptr* actor_out = nullptr) noexcept {
  auto& mem = *env.mem;
  uptr actor = 0;
  uptr comp = 0;
  const uptr slot = rd_ptr(mem, env.main_base + env.build->player_camera_holder);
  const uptr holder = slot ? rd_ptr(mem, slot) : 0;
  if (holder) {
    actor = handle_actor(mem, holder + 0x38);
    comp = camera_component(env, actor);
  }
  if (!comp) {
    actor = game::link_actor();
    comp = camera_component(env, actor);
  }
  if (actor_out)
    *actor_out = comp ? actor : 0;
  return comp;
}

uptr camera_state_of(uptr comp) noexcept { return comp ? comp + game::off::kPlayerCameraState : 0; }

// --- the camera's AI action nodes ---------------------------------------------------------------

bool is_action(const game::GameEnv& env, uptr p, uptr state) noexcept {
  if (!aligned(p) || !env.mem->is_mapped(p, kActionBytes, platform::MemPerm::ReadWrite) ||
      rd_ptr(*env.mem, p + 0x20) != state)
    return false;
  const uptr vt = rd_ptr(*env.mem, p);
  return vt >= env.main_base && vt - env.main_base < kMainVtableMax;
}

void add_unique(std::array<uptr, kCameraActionsMax>& out, usize& n, uptr node) noexcept {
  for (usize i = 0; i < n; ++i)
    if (out[i] == node)
      return;
  out[n++] = node;
}

// actor+0x270 -> +0x48 (AIComponent) -> +0x28 (AIControllerSet) -> entry+0x18 (AIControllerBase,
// +0x1F0 == actor) -> +0x18/+0x20 (units, stride 0x18) -> unit (+0x08 == controller)
// +0x28/+0x30 (nodes, stride 0x18) -> node (+0x20 == the camera state).
usize find_actions_direct(const game::GameEnv& env, uptr actor, uptr state,
                          std::array<uptr, kCameraActionsMax>& out) noexcept {
  auto& mem = *env.mem;
  const uptr comps = rd_ptr(mem, actor + 0x270);
  const uptr ai = aligned(comps) ? rd_ptr(mem, comps + 0x48) : 0;
  const uptr set = aligned(ai) ? rd_ptr(mem, ai + 0x28) : 0;
  const u32 set_n = aligned(set) ? mem.read<u32>(set).value_or(0) : 0;
  if (set_n == 0 || set_n > 32)
    return 0;
  const uptr set_arr = rd_ptr(mem, set + 0x08);
  if (!aligned(set_arr) || !mem.is_mapped(set_arr, usize{set_n} * 8, platform::MemPerm::Read))
    return 0;
  usize n = 0;
  for (u32 i = 0; i < set_n && n < kCameraActionsMax; ++i) {
    const uptr entry = rd_ptr(mem, set_arr + usize{i} * 8);
    const uptr ctrl = aligned(entry) ? rd_ptr(mem, entry + 0x18) : 0;
    if (!aligned(ctrl) || !mem.is_mapped(ctrl, 0x1F8, platform::MemPerm::Read) ||
        rd_ptr(mem, ctrl + 0x1F0) != actor)
      continue;
    const u32 unit_n = mem.read<u32>(ctrl + 0x18).value_or(0);
    const uptr units = rd_ptr(mem, ctrl + 0x20);
    if (unit_n == 0 || unit_n > 64 || !aligned(units) ||
        !mem.is_mapped(units, usize{unit_n} * 0x18, platform::MemPerm::Read))
      continue;
    for (u32 j = 0; j < unit_n && n < kCameraActionsMax; ++j) {
      const uptr unit = rd_ptr(mem, units + usize{j} * 0x18);
      if (!aligned(unit) || !mem.is_mapped(unit, 0x40, platform::MemPerm::Read) ||
          rd_ptr(mem, unit + 0x08) != ctrl)
        continue;
      const u32 node_n = mem.read<u32>(unit + 0x28).value_or(0);
      const uptr nodes = rd_ptr(mem, unit + 0x30);
      if (node_n == 0 || node_n > 1024 || !aligned(nodes) ||
          !mem.is_mapped(nodes, usize{node_n} * 0x18, platform::MemPerm::Read))
        continue;
      for (u32 k = 0; k < node_n && n < kCameraActionsMax; ++k) {
        const uptr node = rd_ptr(mem, nodes + usize{k} * 0x18);
        if (is_action(env, node, state))
          add_unique(out, n, node);
      }
    }
  }
  return n;
}

// A bounded scan of the component's writable region for nodes pointing at the camera state.
usize find_actions_scan(const game::GameEnv& env, uptr comp, uptr state,
                        std::array<uptr, kCameraActionsMax>& out) noexcept {
  const auto region = platform::region_at(comp);
  if (!region || !region->perm.has(platform::MemPerm::ReadWrite))
    return 0;
  uptr lo = comp > region->base + kActionWindow ? comp - kActionWindow : region->base;
  uptr hi = region->end() < region->base ? ~uptr{0} : region->end();
  if (comp <= ~uptr{0} - kActionWindow && hi > comp + kActionWindow)
    hi = comp + kActionWindow;
  lo = (lo + 7u) & ~uptr{7u};
  if (hi < lo + 0x28u)
    return 0;
  usize n = 0;
  for (uptr w = lo + 0x20u; w + 8u <= hi && n < kCameraActionsMax; w += 8u) {
    const uptr q = w - 0x20u;
    if (*reinterpret_cast<const volatile u64*>(w) == state && q + kActionBytes <= hi &&
        is_action(env, q, state))
      out[n++] = q;
  }
  return n;
}

usize find_actions(const game::GameEnv& env, std::array<uptr, kCameraActionsMax>& out) noexcept {
  uptr actor = 0;
  const uptr comp = resolve_camera(env, &actor);
  if (!comp || !actor)
    return 0;
  const uptr state = camera_state_of(comp);
  usize n = find_actions_direct(env, actor, state, out);
  const char* how = "direct";
  if (n == 0) {
    n = find_actions_scan(env, comp, state, out);
    how = "scan";
  }
  if (n)
    platform::log_printf("memfiles: %u camera action(s) found (%s)", static_cast<unsigned>(n), how);
  else
    platform::log_raw("memfiles: no camera action node found");
  return n;
}

// The nodes found on a restore's first frame, written on each frame after.
constinit std::array<uptr, kCameraActionsMax> g_actions{};
constinit usize g_n_actions = 0;

void put_actions(const game::GameEnv& env, const MemfileSlot& st, bool find) noexcept {
  if (find)
    g_n_actions = find_actions(env, g_actions);
  const uptr state = camera_state_of(resolve_camera(env));
  for (usize i = 0; i < g_n_actions;) {
    if (!state || !is_action(env, g_actions[i], state))
      g_actions[i] = g_actions[--g_n_actions];
    else
      ++i;
  }
  for (usize i = 0; i < g_n_actions; ++i) {
    const uptr node = g_actions[i];
    const u32 vt = static_cast<u32>(rd_ptr(*env.mem, node) - env.main_base);
    const u16 idx = env.mem->read<u16>(node + 0x1C).value_or(0);
    i32 match = -1;
    for (i32 k = 0; k < st.camera_actions && k < static_cast<i32>(kCameraActionsMax); ++k) {
      if (st.action_vtable[static_cast<usize>(k)] != vt)
        continue;
      if (st.action_node_idx[static_cast<usize>(k)] == idx) {
        match = k;
        break;
      }
      if (match < 0)
        match = k;
    }
    if (match < 0)
      continue;
    for (const auto& r : kActionRanges)
      copy_plain_floats(*env.mem, node, st.action[static_cast<usize>(match)], r.begin, r.end);
  }
}

}  // namespace

void capture_camera_state(const game::GameEnv& env, MemfileSlot& st) noexcept {
  st.have_camera = false;
  st.have_component = false;
  st.camera_actions = 0;
  if (auto pose = game::CameraSteer::read_pose(); pose.has_value()) {
    st.view[0] = static_cast<f32>(pose->eye[0]);
    st.view[1] = static_cast<f32>(pose->eye[1]);
    st.view[2] = static_cast<f32>(pose->eye[2]);
    st.view[3] = static_cast<f32>(pose->at[0]);
    st.view[4] = static_cast<f32>(pose->at[1]);
    st.view[5] = static_cast<f32>(pose->at[2]);
  }
  const uptr comp = resolve_camera(env);
  if (!comp) {
    platform::log_raw("memfiles: player camera not found");
    return;
  }
  const uptr state = camera_state_of(comp);
  st.have_camera = env.mem->read_bytes(state + kCameraBegin, st.camera).has_value();
  st.have_component = env.mem->read_bytes(comp, st.comp_head).has_value() &&
                      env.mem->read_bytes(state + kCameraTurnOff, st.comp_turn).has_value();
  std::array<uptr, kCameraActionsMax> nodes{};
  const usize n = find_actions(env, nodes);
  for (usize i = 0; i < n; ++i) {
    st.action_vtable[i] = static_cast<u32>(rd_ptr(*env.mem, nodes[i]) - env.main_base);
    st.action_node_idx[i] = env.mem->read<u16>(nodes[i] + 0x1C).value_or(0);
    if (!env.mem->read_bytes(nodes[i], st.action[i]))
      return;
    st.camera_actions = static_cast<i32>(i + 1);
  }
}

bool camera_arrive(const game::GameEnv& env) noexcept {
  const uptr comp = resolve_camera(env);
  if (!comp)
    return false;
  const uptr followed = rd_ptr(*env.mem, comp + 0x38);
  if (!aligned(followed) || !env.mem->is_mapped(followed, 0xC8, platform::MemPerm::Read))
    return false;
  game::call_game<void(uptr)>(env.main_base, env.build->player_camera_arrive, comp);
  return true;
}

bool apply_camera_state(const game::GameEnv& env, const MemfileSlot& st, bool first) noexcept {
  const uptr comp = resolve_camera(env);
  if (!comp)
    return false;
  const uptr state = camera_state_of(comp);
  if (st.have_component) {
    for (const auto& r : kCompHeadRanges)
      copy_plain_floats(*env.mem, comp, st.comp_head, r.begin, r.end);
    copy_plain_floats(*env.mem, state + kCameraTurnOff, st.comp_turn, 0, kCameraTurnBytes);
  }
  put_actions(env, st, first);
  if (st.have_camera) {
    const std::span<const u8> saved(st.camera);
    for (const auto& o : kCameraOrbit)
      (void)env.mem->write_bytes(state + o.offset, saved.subspan(o.offset - kCameraBegin, o.size));
    for (const u16 v : kCameraViews)
      (void)env.mem->write_bytes(state + v, saved.first(kCameraViewBytes));
  }
  game::call_game<void(uptr)>(env.main_base, env.build->player_camera_snap, comp);
  return true;
}

bool camera_drawn(const game::GameEnv& env) noexcept {
  const uptr state = camera_state_of(resolve_camera(env));
  const auto pose = game::CameraSteer::read_pose();
  if (!state || !pose)
    return false;
  for (usize i = 0; i < 3; ++i) {
    const auto e = env.mem->read<f32>(state + kCameraBegin + i * 4);
    if (!e || std::fabs(static_cast<f32>(pose->eye[i]) - *e) > kDrawnNear)
      return false;
  }
  return true;
}

bool camera_angle_exceeded(const MemfileSlot& st) noexcept {
  auto pose = game::CameraSteer::read_pose();
  if (!pose.has_value())
    return false;
  const f32 sx = st.view[3] - st.view[0];
  const f32 sz = st.view[5] - st.view[2];
  const f32 cx = static_cast<f32>(pose->at[0] - pose->eye[0]);
  const f32 cz = static_cast<f32>(pose->at[2] - pose->eye[2]);
  const f32 sl = fast_sqrtf(sx * sx + sz * sz);
  const f32 cl = fast_sqrtf(cx * cx + cz * cz);
  if (sl < 0.01f || cl < 0.01f)
    return false;
  const f32 dot = std::clamp((sx * cx + sz * cz) / (sl * cl), -1.0f, 1.0f);
  const f32 cos_thresh = std::cos(kCameraTurnedDeg * kDegToRad);
  return dot < cos_thresh;
}

}  // namespace gz::features
