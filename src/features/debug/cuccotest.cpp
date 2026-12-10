#include "features/debug/cuccotest.hpp"

#include <array>

#include "app/binds.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "features/link/levitate.hpp"
#include "features/link/position.hpp"
#include "features/views/drownview.hpp"
#include "game/actors.hpp"
#include "game/link.hpp"
#include "platform/input.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"
#include "render/cpu_ui.hpp"

namespace gz::features {

namespace {

constinit CuccoTestFeature g_cuccotest{};

constexpr Vec3 kLedge{-25.320f, 100.107f, 46.580f};  // on the well's ledge, the water in front
constexpr f32 kLedgeFacing = 185.5f;
constexpr f32 kStep = 0.3f;  // metres Link is moved at a time with the cucco
constexpr i32 kStepFrames = 3;
constexpr f32 kRise = 2.0f;      // height above both ends on the way, clear of the ground
constexpr f32 kGrabY = 99.72f;   // A again once the set down cucco falls below this
constexpr f32 kMissedY = 99.30f;  // ... or it's too late
constexpr i32 kPressFrames = 2;
constexpr i32 kTries = 3;

f32 link_facing_deg() noexcept {
  const auto f = game::link_facing();
  if (!f)
    return -1.0f;
  const f32 d = atan2f(static_cast<f32>(f->fx), static_cast<f32>(f->fz)) * (180.0f / 3.14159265f);
  return d < 0.0f ? d + 360.0f : d;
}

// The state is a drowning one: in the water, looking for land, jumping...
bool drowning(std::string_view s) noexcept {
  return !s.empty() && s != "idle" && s != "-" && s != "respawned" && s != "jumped out";
}

}  // namespace

void CuccoTestFeature::move_link(Vec3 p) noexcept {
  auto& pos = position_feature();
  if (!slot_kept_) {
    kept_slot_ = pos.copy_slot();
    slot_kept_ = true;
  }
  pos.set_saved(p.x, p.y, p.z, kLedgeFacing);
  (void)pos.load_now();
}

CuccoTestFeature& cuccotest_feature() noexcept { return g_cuccotest; }

bool CuccoTestFeature::cucco_at(Vec3& out) const noexcept {
  game::ActorInfo a{};
  if (cucco_ == 0 || !game::actor_read(cucco_, a) || a.pos.y != a.pos.y)
    return false;
  out = a.pos;
  return true;
}

// The cucco straight above Link, where he carries it.
bool CuccoTestFeature::held() const noexcept {
  const auto l = game::link_drawn_pos();
  Vec3 c{};
  if (!l || !cucco_at(c))
    return false;
  const f32 dx = c.x - l->x, dz = c.z - l->z, dy = c.y - l->y;
  return dx * dx + dz * dz < 0.09f && dy > 0.7f && dy < 1.1f;
}

bool CuccoTestFeature::find_held() noexcept {
  std::array<game::ActorNear, 24> near{};
  const usize n = game::actors_near(3.0f, near);
  for (usize i = 0; i < n; ++i) {
    if (near[i].name.view() != "Animal_Cucco")
      continue;
    cucco_ = near[i].ptr;
    if (held())
      return true;
  }
  cucco_ = 0;
  return false;
}

// Its drowning state in words ("idle", "in the water", "looking for land", "jump 2 of 3"...).
void CuccoTestFeature::drown_state(FixedString<48>& out) noexcept {
  auto& dv = drownview_feature();
  if (dv.watched() != cucco_)
    dv.watch(cucco_);
  out.clear();
  auto sink = out.sink();
  dv.text(kDwState, sink);
}

void CuccoTestFeature::press_a() noexcept { press_left_ = kPressFrames; }

void CuccoTestFeature::go(State s) noexcept {
  state_ = s;
  frames_ = 0;
}

void CuccoTestFeature::stop(std::string_view why) noexcept {
  press_left_ = 0;
  state_ = State::Off;
  if (slot_kept_) {
    position_feature().restore_slot(kept_slot_);
    slot_kept_ = false;
  }
  platform::log_printf("cucco test: %.*s", static_cast<int>(why.size()), why.data());
  render::post_noticef("cucco test: %.*s", static_cast<int>(why.size()), why.data());
}

void CuccoTestFeature::toggle() noexcept {
  if (state_ != State::Off) {
    stop("stopped");
    return;
  }
  if (!find_held()) {
    render::post_notice("cucco test: pick up a cucco first (at the edge, facing the water)");
    return;
  }
  tries_ = 0;
  const auto l = game::link_drawn_pos();
  if (!l) {
    render::post_notice("cucco test: Link not found");
    return;
  }
  if (!move) {
    go(State::Start);
    render::post_notice("cucco test: close the menu (choose it again to stop)");
    return;
  }
  // To the ledge: up, across, down (or straight there when he's already close).
  const f32 top = (l->y > kLedge.y ? l->y : kLedge.y) + kRise;
  const f32 dx = kLedge.x - l->x, dz = kLedge.z - l->z;
  cur_ = *l;
  way_n_ = 0;
  if (dx * dx + dz * dz > 0.25f) {
    way_[0] = {l->x, top, l->z};
    way_[1] = {kLedge.x, top, kLedge.z};
    way_n_ = 2;
  }
  way_[way_n_++] = kLedge;
  way_i_ = 0;
  lost_ = 0;
  go(State::Move);
  render::post_notice("cucco test: close the menu (choose it again to stop)");
}

void CuccoTestFeature::on_frame_end() noexcept {
  auto& arb = platform::npad_input().arbitrator();
  if (press_left_ > 0) {
    --press_left_;
    arb.test_buttons = app::btn::A;
    pressing_ = true;
  } else if (pressing_) {
    arb.test_buttons = 0;
    pressing_ = false;
  }
}

void CuccoTestFeature::on_frame(bool menu_open) noexcept {
  if (state_ == State::Off || menu_open)
    return;
  if (drownview_feature().kind(cucco_) != kDrownCucco) {
    stop("the cucco is gone");
    return;
  }
  const auto lp = game::link_drawn_pos();
  if (levitate_feature().record_status() != LinkRecordStatus::Ready || !lp)
    return;
  const Vec3 l = *lp;
  ++frames_;
  switch (state_) {
    case State::Move: {
      lost_ = held() ? 0 : lost_ + 1;
      if (lost_ > 45) {
        stop("the cucco left his hands on the way to the ledge");
        return;
      }
      if ((frames_ - 1) % kStepFrames != 0)
        break;
      const Vec3 to = way_[way_i_];
      const Vec3 d = to - cur_;
      const f32 len = fast_sqrtf(d.len_sq());
      if (len <= kStep) {
        cur_ = to;
        ++way_i_;
      } else {
        cur_ = {cur_.x + d.x * (kStep / len), cur_.y + d.y * (kStep / len),
                cur_.z + d.z * (kStep / len)};
      }
      move_link(cur_);
      if (way_i_ >= way_n_) {
        tries_ = 0;
        go(State::Settle);
      }
      break;
    }

    case State::Settle: {  // put on the ledge until he stays within 1 cm, facing the water, holding it
      if (frames_ % kStepFrames != 0)
        break;
      const f32 dx = l.x - kLedge.x, dz = l.z - kLedge.z;
      f32 turn = link_facing_deg() - kLedgeFacing;
      turn = turn > 180.0f ? turn - 360.0f : turn < -180.0f ? turn + 360.0f : turn;
      if (dx * dx + dz * dz < 0.0001f && turn < 0.5f && turn > -0.5f && held()) {
        tries_ = 0;
        go(State::Start);
        break;
      }
      if (++tries_ > 20) {
        stop(held() ? "Link wouldn't stay on the ledge" : "the cucco left his hands on the ledge");
        return;
      }
      move_link(kLedge);
      break;
    }

    case State::Start:
      presses_ = 0;
      press_a();
      go(State::SetDown);
      break;

    case State::SetDown:  // until it's out of his hands
      if (!held() && frames_ > 3) {
        go(State::Fall);
      } else if (frames_ > 40) {
        if (++presses_ > 2) {
          stop("Link won't set the cucco down");
          return;
        }
        press_a();
        frames_ = 0;
      }
      break;

    case State::Fall: {  // A again as it falls past kGrabY
      Vec3 c{};
      if (!cucco_at(c))
        break;
      if (c.y < kMissedY || frames_ > 120) {
        FixedString<48> s;
        drown_state(s);
        FixedString<128> why("missed (the cucco at y ");
        why.append_fixed(c.y, 2);
        why.append(" after ");
        why.append_int(frames_);
        why.append(" frames: ");
        why.append(s.view());
        why.append(")");
        stop(why.view());
        return;
      }
      if (c.y < kGrabY) {
        grab_y_ = c.y;
        press_a();
        drowning_n_ = 0;
        go(State::Grab);
      }
      break;
    }

    case State::Grab: {  // stored: drowning on in his hands
      FixedString<48> s;
      drown_state(s);
      drowning_n_ = held() && drowning(s.view()) ? drowning_n_ + 1 : 0;
      FixedString<128> why;
      if (drowning_n_ >= 4) {
        why.append("stored (");
        why.append(s.view());
        why.append(" in his hands; A at y ");
        why.append_fixed(grab_y_, 2);
        why.append(")");
        stop(why.view());
        return;
      }
      if (frames_ > 90) {
        if (!held()) {
          why.append("not caught (A at y ");
          why.append_fixed(grab_y_, 2);
          why.append("; the cucco: ");
          why.append(s.view());
          why.append(")");
          stop(why.view());
          return;
        }
        if (++tries_ >= kTries) {
          why.append("caught but not drowning, ");
          why.append_int(tries_);
          why.append(" times (A at y ");
          why.append_fixed(grab_y_, 2);
          why.append(")");
          stop(why.view());
          return;
        }
        why.append("cucco test: caught but not drowning (A at y ");
        why.append_fixed(grab_y_, 2);
        why.append("; ");
        why.append(s.view());
        why.append("): again");
        platform::log_raw(why.view());
        go(State::Start);
      }
      break;
    }

    default:
      break;
  }
}

void CuccoTestFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.submenu("tests", [this](app::MenuBuilder& t) {
      t.heading("cucco tests")
          .action("Try to Drown",
                  [this]() noexcept {
                    toggle();
                    if (running())
                      app::menu_system().set_open(false);
                  })
          .hint("Link holding a cucco: (to the well's ledge first, if ticked below) sets it down and "
                "catches it as it falls in, so it drowns in his hands (L again: stop)")
          .check(
              "move Link to the ledge", [this]() noexcept { return move; },
              [this](bool on) noexcept { move = on; })
          .hint("on: the test takes him to Kakariko's well's ledge, facing the water, first; off: "
                "it starts where he stands (put him at the edge facing the water)")
          .end_group();
    });
  });
}

}  // namespace gz::features
