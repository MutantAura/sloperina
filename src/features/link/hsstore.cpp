#include "features/link/hsstore.hpp"

#include <cstdio>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "game/link.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {

constexpr u32 kActorComponents = 0x270;
constexpr u32 kComponentsAi = 0x3D8;
constexpr u32 kComponentsHit = 0x2B8;
constexpr u32 kAiBucketsPtr = 0x20;
constexpr u32 kAiBucketCount = 0x2C;
constexpr u32 kBucketStride = 0x38;

constexpr u32 kKeyLongshot = 0xAD28A0F2u;
constexpr u32 kKeyHookshot = 0x9472DF51u;

constexpr u32 kRecAimPos = 0xAC;
constexpr u32 kRecActive = 0xD8;
constexpr u32 kRecHookState = 0xDE;
constexpr u32 kRecReady = 0xE0;

constinit HsStoreFeature g_hsstore{};

}  // namespace

HsStoreFeature& hsstore_feature() noexcept { return g_hsstore; }

std::optional<HookshotState> HsStoreFeature::read_state() const noexcept {
  const auto env = game::active_env();
  const uptr actor = game::link_actor();
  if (!env.mem || !actor)
    return std::nullopt;
  auto& mem = *env.mem;
  auto comps = mem.read_ptr(actor + kActorComponents);
  if (!comps.has_value() || *comps < 0x1000u)
    return std::nullopt;
  auto ai = mem.read_ptr(*comps + kComponentsAi);
  if (!ai.has_value() || *ai < 0x1000u)
    return std::nullopt;

  auto buckets = mem.read_ptr(*ai + kAiBucketsPtr);
  auto count = mem.read<u32>(*ai + kAiBucketCount);
  if (!buckets.has_value() || *buckets < 0x1000u || !count.has_value() || *count > 64u)
    return std::nullopt;

  for (u32 i = 0; i < *count; ++i) {
    const uptr b = *buckets + static_cast<uptr>(i) * kBucketStride;
    auto key = mem.read<u32>(b);
    if (!key.has_value() || (*key != kKeyLongshot && *key != kKeyHookshot))
      continue;
    auto nrec = mem.read<u32>(b + 0x08);
    auto recs = mem.read_ptr(b + 0x10);
    if (!nrec.has_value() || *nrec == 0u || !recs.has_value() || *recs < 0x1000u)
      continue;

    const uptr r = *recs;
    auto act = mem.read<u8>(r + kRecActive);
    auto st = mem.read<u8>(r + kRecHookState);
    auto rdy = mem.read<u8>(r + kRecReady);
    auto aim = mem.read<Vec3>(r + kRecAimPos);
    if (!act.has_value() || !st.has_value() || !rdy.has_value() || !aim.has_value())
      continue;

    HookshotState hs{};
    hs.active = (*act != 0);
    hs.hook_state = *st;
    hs.stored = (!hs.active && *st == 0 && *rdy == 0);
    hs.aim_pos = *aim;
    return hs;
  }
  return std::nullopt;
}

std::optional<Vec3> HsStoreFeature::hook_pos() const noexcept {
  if (!has_hook_pos_)
    return std::nullopt;
  return last_hook_pos_;
}

void HsStoreFeature::on_frame(bool /*menu_open*/) noexcept {
  auto st = read_state();
  if (!st.has_value()) {
    prev_active_ = false;
    has_hook_pos_ = false;
    has_furthest_ = false;
    return;
  }

  // Track live Shootable_Hook actor position and furthest point while active.
  std::array<uptr, 4> hooks{};
  const usize nh = game::actors_named("Shootable_Hook", hooks);
  game::ActorInfo hook_info{};
  if (nh > 0 && game::actor_read(hooks[0], hook_info)) {
    last_hook_pos_ = hook_info.pos;
    has_hook_pos_ = true;
    if (st->active) {
      if (auto lp = game::link_drawn_pos(); lp.has_value()) {
        const f32 d_cur = (last_hook_pos_ - *lp).len_sq();
        const f32 d_max = has_furthest_ ? (furthest_pos_ - *lp).len_sq() : -1.0f;
        if (!has_furthest_ || d_cur > d_max) {
          furthest_pos_ = last_hook_pos_;
          has_furthest_ = true;
        }
      }
    } else if (!st->stored) {
      has_furthest_ = false;
    }
  } else if (st->stored || st->active) {
    last_hook_pos_ = st->aim_pos;
    has_hook_pos_ = true;
  } else {
    has_hook_pos_ = false;
    has_furthest_ = false;
  }

  const auto env = game::active_env();
  if (force_storage && env.valid() && env.build->hs_hit_vt && !prev_active_ &&
      st->active && st->hook_state == 0 && !st->stored) {
    const uptr actor = game::link_actor();
    if (actor) {
      auto& mem = *env.mem;
      if (auto comps = mem.read_ptr(actor + kActorComponents);
          comps.has_value() && *comps >= 0x1000u) {
        if (auto hit = mem.read_ptr(*comps + kComponentsHit); hit.has_value() && *hit >= 0x1000u) {
          (void)mem.write<u32>(*hit + 0xF4, 0u);
          (void)mem.write<u8>(*hit + 0x2D1, 2u);
        }
      }
    }
  }
  prev_active_ = st->active;
}

void HsStoreFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!show_overlay)
    return;
  auto st = read_state();
  if (!st.has_value() || (!st->stored && !st->active && !has_hook_pos_))
    return;
  const Vec3 pos = has_hook_pos_ ? last_hook_pos_ : st->aim_pos;
  const u32 col = st->stored ? 0xFFFACC15u : 0xFF38BDF8u;
  ov.beam(pos, 0.35f, 2.0f, col, false);
  ov.box(pos, {0.25f, 0.25f, 0.25f}, col, false);
  if (auto lp = game::link_drawn_pos(); lp.has_value())
    ov.line(*lp + Vec3{0.0f, 1.0f, 0.0f}, pos, col, false);
  if (has_furthest_)
    ov.box(furthest_pos_, {0.18f, 0.18f, 0.18f}, 0xFFF97316u, false);
  ov.label({pos.x, pos.y + 2.2f, pos.z}, st->stored ? "HS STORED" : "HS HOOK", col);
}

void HsStoreFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("scene interaction", [&](app::MenuBuilder& sub) {
      sub.setting_toggle("show hookshot hook", show_overlay)
          .hint("draw the hookshot hook position and tether in 3D");
    });
    // Forcing storage needs the hookshot-hit vtable, only known for 1.0.0.
    if (const auto& env = game::active_env(); env.valid() && env.build->hs_hit_vt) {
      link.submenu("actions", [&](app::MenuBuilder& sub) {
        sub.setting_toggle("force hookshot storage", force_storage)
            .hint("force hookshot storage state");
      });
    }
  });
}

void HsStoreFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit("hs_overlay", show_overlay);
  v.visit("hs_force", force_storage);
}

bool HsStoreFeature::on_remote(std::string_view cmd, std::string_view /*args*/,
                               StringSink& out) noexcept {
  if (!iequals(cmd, "hsstore"))
    return false;
  auto st = read_state();
  if (!st.has_value()) {
    out.append("hsstore=N/A\n");
    return true;
  }
  char buf[96]{};
  std::snprintf(buf, sizeof(buf), "hsstore active=%d stored=%d state=%u aim=(%.1f,%.1f,%.1f)\n",
                st->active ? 1 : 0, st->stored ? 1 : 0, st->hook_state, st->aim_pos.x,
                st->aim_pos.y, st->aim_pos.z);
  out.append(buf);
  return true;
}

}  // namespace gz::features
