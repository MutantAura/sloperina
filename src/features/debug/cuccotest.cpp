#include "features/debug/cuccotest.hpp"

#include <algorithm>
#include <array>
#include <span>

#include "app/binds.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "features/debug/freecam.hpp"
#include "features/debug/placer.hpp"
#include "features/link/levitate.hpp"
#include "features/link/position.hpp"
#include "features/views/drownview.hpp"
#include "game/actors.hpp"
#include "game/link.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"
#include "render/ui_frame.hpp"

namespace gz::features {

namespace {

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
  const f32 d = game::read_link_state().facing;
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

constinit CuccoTestFeature g_cuccotest{};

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
  const f32 dy = c.y - l->y;
  return dist_sq_xz(c, *l) < 0.09f && dy > 0.7f && dy < 1.1f;
}

bool CuccoTestFeature::find_held() noexcept {
  std::array<game::ActorNear, 24> near{};
  const usize n = game::actors_near(3.0f, near);
  for (const game::ActorNear& a : std::span(near).first(n)) {
    if (a.name.view() != "Animal_Cucco")
      continue;
    cucco_ = a.ptr;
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
  count_ = 0;
}

void CuccoTestFeature::stop(std::string_view why) noexcept {
  press_left_ = 0;
  state_ = State::Off;
  if (slot_kept_) {
    position_feature().restore_slot(kept_slot_);
    slot_kept_ = false;
  }
  platform::log_printf("cucco test: %.*s", static_cast<int>(why.size()), why.data());
  render::post_noticef("cucco test: %s", FixedString<96>(why).c_str());
}

void CuccoTestFeature::toggle() noexcept {
  if (running()) {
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
  const f32 top = std::max(kLedge.y, l->y) + kRise;
  cur_ = *l;
  way_n_ = 0;
  way_at_ = 0;
  if (dist_sq_xz(kLedge, *l) > 0.25f) {
    way_[0] = {l->x, top, l->z};
    way_[1] = {kLedge.x, top, kLedge.z};
    way_n_ = 2;
  }
  way_[way_n_++] = kLedge;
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

void CuccoTestFeature::frame_move() noexcept {
  count_ = held() ? 0 : count_ + 1;
  if (count_ > 45) {
    stop("the cucco left his hands on the way to the ledge");
    return;
  }
  if ((frames_ - 1) % kStepFrames != 0)
    return;
  const Vec3 to = way_[way_at_];
  const Vec3 d = to - cur_;
  const f32 len = d.length();
  if (len <= kStep) {
    cur_ = to;
    ++way_at_;
  } else {
    cur_ += d * (kStep / len);
  }
  move_link(cur_);
  if (way_at_ >= way_n_)
    go(State::Settle);
}

// Put on the ledge until he stays within 1 cm, facing the water, holding it.
void CuccoTestFeature::frame_settle(Vec3 link) noexcept {
  if (frames_ % kStepFrames != 0)
    return;
  f32 turn = link_facing_deg() - kLedgeFacing;
  turn = turn > 180.0f ? turn - 360.0f : turn < -180.0f ? turn + 360.0f : turn;
  if (dist_sq_xz(link, kLedge) < 0.0001f && turn < 0.5f && turn > -0.5f && held()) {
    tries_ = 0;
    go(State::Start);
    return;
  }
  if (++count_ > 20) {
    stop(held() ? "Link wouldn't stay on the ledge" : "the cucco left his hands on the ledge");
    return;
  }
  move_link(kLedge);
}

void CuccoTestFeature::frame_set_down() noexcept {
  if (!held() && frames_ > 3) {
    go(State::Fall);
  } else if (frames_ > 40) {
    if (++count_ > 2) {
      stop("Link won't set the cucco down");
      return;
    }
    press_a();
    frames_ = 0;
  }
}

void CuccoTestFeature::frame_grab() noexcept {
  FixedString<48> s;
  drown_state(s);
  count_ = held() && drowning(s.view()) ? count_ + 1 : 0;
  FixedString<128> why;
  if (count_ >= 4) {
    why.cat("stored (", s.view(), " in his hands; A at y ", Fixed{grab_y_, 2}, ")");
    stop(why.view());
    return;
  }
  if (frames_ <= 90)
    return;
  if (!held()) {
    why.cat("not caught (A at y ", Fixed{grab_y_, 2}, "; the cucco: ", s.view(), ")");
    stop(why.view());
    return;
  }
  if (++tries_ >= kTries) {
    why.cat("caught but not drowning, ", tries_, " times (A at y ", Fixed{grab_y_, 2}, ")");
    stop(why.view());
    return;
  }
  why.cat("cucco test: caught but not drowning (A at y ", Fixed{grab_y_, 2}, "; ", s.view());
  why.cat("): again");
  platform::log_printf("%s", why.c_str());
  go(State::Start);
}

void CuccoTestFeature::on_frame(bool menu_open) noexcept {
  // It waits while the menu, the placer or the free camera has the controls.
  const bool controls_taken =
      menu_open || placer_feature().mode != PlacerMode::Off || freecam_feature().enabled;
  if (!running() || controls_taken)
    return;
  if (drownview_feature().kind(cucco_) != kDrownCucco) {
    stop("the cucco is gone");
    return;
  }
  const auto lp = game::link_drawn_pos();
  if (levitate_feature().record_status() != LinkRecordStatus::Ready || !lp)
    return;
  ++frames_;
  switch (state_) {
    case State::Off:
      break;
    case State::Move:
      frame_move();
      break;
    case State::Settle:
      frame_settle(*lp);
      break;
    case State::Start:
      press_a();
      go(State::SetDown);
      break;
    case State::SetDown:
      frame_set_down();
      break;
    case State::Fall: {  // A again as it falls past kGrabY
      Vec3 c{};
      if (!cucco_at(c))
        return;
      if (c.y < kMissedY || frames_ > 120) {
        FixedString<48> s;
        drown_state(s);
        FixedString<128> why("missed (the cucco at y ");
        why.cat(Fixed{c.y, 2}, " after ", frames_, " frames: ", s.view(), ")");
        stop(why.view());
      } else if (c.y < kGrabY) {
        press_a();
        grab_y_ = c.y;
        go(State::Grab);
      }
      break;
    }
    case State::Grab:
      frame_grab();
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
          .log_label("cucco test: Try to Drown")
          .check(
              "move Link to the ledge", [this]() noexcept { return move; },
              [this](bool on) noexcept { move = on; })
          .hint("on: the test takes him to Kakariko's well's ledge, facing the water, first; off: "
                "it starts where he stands (put him at the edge facing the water)")
          .log_label("cucco test, move Link to the ledge:")
          .end_group();
    });
  });
}

}  // namespace gz::features
