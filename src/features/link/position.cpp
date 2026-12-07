#include "features/link/position.hpp"

#include <cmath>
#include <cstdio>

#include "app/binds.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "features/link/levitate.hpp"
#include "features/link/lock.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"
#include "render/cpu_ui.hpp"

namespace gz::features {

namespace {

constexpr i32 kSettleFrames = 20;
constexpr i32 kMaxWrites = 4;
constexpr i32 kRetryEvery = 3;
constexpr f64 kNear = 1.0;
constexpr f64 kPi = 3.14159265358979;

constexpr f64 abs_d(f64 v) noexcept { return v < 0.0 ? -v : v; }

constinit PositionFeature g_position{};

void act_save(void*) noexcept { g_position.save_now(); }
void act_load(void*) noexcept { (void)g_position.load_now(); }

void nudge_link_axis(int axis, f64 delta) noexcept {
  auto p = game::link_drawn_pos();
  if (!p.has_value())
    return;
  f64 x = p->x + (axis == 0 ? delta : 0.0);
  f64 y = p->y + (axis == 1 ? delta : 0.0);
  f64 z = p->z + (axis == 2 ? delta : 0.0);
  (void)g_position.goto_pos_quiet(x, y, z);
}

bool parse_f64_simple(std::string_view sv, f64& out) noexcept {
  sv = trim_ascii(sv);
  if (sv.empty())
    return false;
  bool neg = false;
  if (sv.front() == '-') {
    neg = true;
    sv.remove_prefix(1);
  } else if (sv.front() == '+') {
    sv.remove_prefix(1);
  }
  if (sv.empty())
    return false;
  f64 whole = 0.0;
  f64 frac = 0.0;
  f64 div = 1.0;
  bool seen_dot = false;
  bool seen_digit = false;
  for (char c : sv) {
    if (c == '.') {
      if (seen_dot)
        return false;
      seen_dot = true;
    } else if (c >= '0' && c <= '9') {
      seen_digit = true;
      if (!seen_dot) {
        whole = whole * 10.0 + static_cast<f64>(c - '0');
      } else {
        div *= 10.0;
        frac += static_cast<f64>(c - '0') / div;
      }
    } else {
      return false;
    }
  }
  if (!seen_digit)
    return false;
  out = neg ? -(whole + frac) : (whole + frac);
  return true;
}

}  // namespace

PositionFeature& position_feature() noexcept { return g_position; }

bool PositionFeature::in_saved_map() const noexcept {
  if (active_.map.empty())
    return true;
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return true;
  auto m = gd->get_str(game::field::kCurrentMap);
  return !m.has_value() || m->empty() || m->view() == active_.map.view();
}

void PositionFeature::save_now() noexcept {
  auto p = game::link_drawn_pos();
  if (!p.has_value()) {
    platform::log_raw("save position: Link not found");
    render::post_notice("save position: Link not found");
    return;
  }
  slot_.x = p->x;
  slot_.y = p->y;
  slot_.z = p->z;
  slot_.fx = 0.0;
  slot_.fz = 0.0;
  if (auto f = game::link_facing(); f.has_value()) {
    slot_.fx = f->fx;
    slot_.fz = f->fz;
  }
  slot_.map.clear();
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
      slot_.map.assign(m->view());
  }
  saved_ = true;
  active_ = slot_;
  platform::log_raw("position saved");
  render::post_notice("position saved");
}

void PositionFeature::set_saved(f64 x, f64 y, f64 z, f64 facing_degrees) noexcept {
  const f64 rad = facing_degrees * (kPi / 180.0);
  slot_.x = x;
  slot_.y = y;
  slot_.z = z;
  slot_.fx = sinf(static_cast<f32>(rad));
  slot_.fz = cosf(static_cast<f32>(rad));
  slot_.map.clear();
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
      slot_.map.assign(m->view());
  }
  saved_ = true;
  active_ = slot_;
}

bool PositionFeature::goto_pos(f64 x, f64 y, f64 z) noexcept {
  if (pending_ || settle_ > 0)
    return false;
  quiet_ = false;
  if (levitate_feature().record_status() != LinkRecordStatus::Ready)
    return false;
  active_.x = x;
  active_.y = y;
  active_.z = z;
  active_.fx = 0.0;
  active_.fz = 0.0;
  active_.map.clear();
  if (auto gd = game::active_gamedata(); gd.has_value()) {
    if (auto m = gd->get_str(game::field::kCurrentMap); m.has_value())
      active_.map.assign(m->view());
  }
  pending_ = true;
  return true;
}

bool PositionFeature::goto_pos_quiet(f64 x, f64 y, f64 z) noexcept {
  if (pending_ || settle_ > 0)
    return false;
  const bool ok = goto_pos(x, y, z);
  quiet_ = ok;
  return ok;
}

bool PositionFeature::load_now() noexcept {
  if (!saved_)
    return false;
  active_ = slot_;
  if (!in_saved_map()) {
    platform::log_raw("position load: saved position is in another map");
    render::post_notice("load position: saved position is in another map");
    return false;
  }
  if (levitate_feature().record_status() != LinkRecordStatus::Ready) {
    platform::log_raw("position load: Link not found");
    render::post_notice("load position: Link not found");
    return false;
  }
  quiet_ = false;
  pending_ = true;
  return true;
}

bool PositionFeature::write_saved() noexcept {
  ++writes_;
  return levitate_feature().record_move(active_.x, active_.y, active_.z, 0.0f, 0.0f,
                                        kSettleFrames + 2);
}

bool PositionFeature::link_there() const noexcept {
  auto d = game::link_drawn_pos();
  return d.has_value() && abs_d(d->x - active_.x) < kNear && abs_d(d->y - active_.y) < kNear &&
         abs_d(d->z - active_.z) < kNear;
}

void PositionFeature::face_saved() noexcept {
  if (active_.fx == 0.0 && active_.fz == 0.0)
    return;
  auto cur = game::link_facing();
  if (!cur.has_value())
    return;
  f64 turn = atan2f(static_cast<f32>(active_.fx), static_cast<f32>(active_.fz)) -
             atan2f(static_cast<f32>(cur->fx), static_cast<f32>(cur->fz));
  if (turn > kPi)
    turn -= 2.0 * kPi;
  else if (turn < -kPi)
    turn += 2.0 * kPi;
  (void)levitate_feature().record_turn(turn);
}

void PositionFeature::settle_done() noexcept {
  settle_ = 0;
  lock_feature().hold_set(false);
}

void PositionFeature::settle_step() noexcept {
  if (!in_saved_map() || levitate_feature().record_status() != LinkRecordStatus::Ready) {
    settle_done();
    return;
  }
  if (link_there()) {
    face_saved();
    if (!quiet_) {
      platform::log_raw("position loaded");
      render::post_notice("position loaded");
    }
    settle_done();
    return;
  }
  if (--settle_ == 0) {
    lock_feature().hold_set(false);
    levitate_feature().record_resync();
    if (!quiet_) {
      platform::log_raw("position load failed after retries");
      render::post_notice("load position didn't work, try again");
    }
    return;
  }
  if (writes_ < kMaxWrites && ((kSettleFrames - settle_) % kRetryEvery) == 0)
    (void)write_saved();
}

void PositionFeature::on_frame(bool menu_open) noexcept {
  if (!menu_open) {
    if (app::binds().triggered(app::Command::SavePos))
      save_now();
    else if (app::binds().triggered(app::Command::LoadPos))
      (void)load_now();
  }

  const u32 load_mask = app::binds().mask(app::Command::LoadPos);
  const bool load_held = (platform::npad_input().held() & load_mask) != 0;
  if (pending_ && levitate_feature().record_status() == LinkRecordStatus::Ready && !load_held) {
    pending_ = false;
    writes_ = 0;
    lock_feature().hold_set(true);
    if (write_saved())
      settle_ = kSettleFrames;
    else
      lock_feature().hold_set(false);
  } else if (settle_ > 0) {
    settle_step();
  }
}

void PositionFeature::on_menu(app::MenuBuilder& root) noexcept {
  static constinit i32 step_idx = 2;  // default 1m
  static constexpr std::array<std::string_view, 4> kStepLabels = {"0.01", "0.1", "1", "10"};
  static constexpr std::array<double, 4> kStepVals = {0.01, 0.1, 1.0, 10.0};

  auto add_axis = [](app::MenuBuilder& sub, std::string_view lbl, int axis) {
    sub.dynamic_value(
           lbl,
           [](void* ctx, StringSink& out) noexcept {
             const int ax = static_cast<int>(reinterpret_cast<intptr_t>(ctx));
             if (auto p = game::link_drawn_pos(); p.has_value()) {
               const double v = (ax == 0) ? p->x : (ax == 1 ? p->y : p->z);
               char buf[24]{};
               std::snprintf(buf, sizeof(buf), "%.2f", v);
               out.append(buf);
             } else {
               out.append("N/A");
             }
           },
           reinterpret_cast<void*>(static_cast<intptr_t>(axis)), true,
           [axis]() noexcept { nudge_link_axis(axis, kStepVals[static_cast<usize>(step_idx)]); })
        .hint("d-left/right: move Link by step");
    if (auto* p = app::menu_system().page(sub.page_id()); p && !p->items.empty()) {
      if (auto* dv = std::get_if<app::DynamicValueData>(&p->items.back().data)) {
        dv->on_change = [](int delta, void* ctx) noexcept {
          const int ax = static_cast<int>(reinterpret_cast<intptr_t>(ctx));
          nudge_link_axis(ax, static_cast<double>(delta) * kStepVals[static_cast<usize>(step_idx)]);
        };
      }
    }
  };

  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("position", [&](app::MenuBuilder& sub) {
      add_axis(sub, "x", 0);
      add_axis(sub, "y", 1);
      add_axis(sub, "z", 2);
      sub.choice("step (m)", step_idx, kStepLabels)
          .hint("distance moved per d-left/right press")
          .setting_toggle("lock X", lock_feature().lock_x)
          .hint("hold Link's X coordinate")
          .setting_toggle("lock Y", lock_feature().lock_y)
          .hint("hold Link's Y coordinate")
          .setting_toggle("lock Z", lock_feature().lock_z)
          .hint("hold Link's Z coordinate")
          .action("save position ({bind_save_pos})", act_save)
          .hint("{bind_save_pos}: save Link's position")
          .action("load position ({bind_load_pos})", act_load)
          .hint("{bind_load_pos}: restore saved position");
    });
  });
}

bool PositionFeature::on_remote(std::string_view cmd, std::string_view args,
                                StringSink& out) noexcept {
  if (!iequals(cmd, "pos") && !iequals(cmd, "place"))
    return false;
  if (iequals(cmd, "place")) {
    f64 x = 0, y = 0, z = 0, deg = 0;
    const usize s1 = args.find(' ');
    if (s1 == std::string_view::npos) {
      out.append("err: place <x> <y> <z> [deg]\n");
      return true;
    }
    const std::string_view rest1 = trim_ascii(sv_slice(args, s1 + 1));
    const usize s2 = rest1.find(' ');
    if (s2 == std::string_view::npos) {
      out.append("err: place <x> <y> <z> [deg]\n");
      return true;
    }
    const std::string_view rest2 = trim_ascii(sv_slice(rest1, s2 + 1));
    const usize s3 = rest2.find(' ');
    const std::string_view z_sv = s3 == std::string_view::npos ? rest2 : sv_slice(rest2, 0, s3);
    if (!parse_f64_simple(sv_slice(args, 0, s1), x) ||
        !parse_f64_simple(sv_slice(rest1, 0, s2), y) || !parse_f64_simple(z_sv, z)) {
      out.append("err: bad coords\n");
      return true;
    }
    if (s3 != std::string_view::npos)
      (void)parse_f64_simple(sv_slice(rest2, s3 + 1), deg);
    set_saved(x, y, z, deg);
    (void)load_now();
    out.append("place ok\n");
    return true;
  }
  if (iequals(args, "save")) {
    save_now();
    out.append(saved_ ? "pos saved\n" : "pos save failed\n");
    return true;
  }
  if (iequals(args, "load")) {
    out.append(load_now() ? "pos loaded\n" : "pos load failed\n");
    return true;
  }
  out.append("err: pos <save|load>\n");
  return true;
}

}  // namespace gz::features
