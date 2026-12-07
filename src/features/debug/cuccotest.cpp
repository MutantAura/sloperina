#include "features/debug/cuccotest.hpp"

#include "app/binds.hpp"
#include "app/ui/builder.hpp"
#include "features/link/position.hpp"
#include "features/views/drownview.hpp"
#include "game/link.hpp"
#include "platform/input.hpp"
#include "platform/log.hpp"

namespace gz::features {

namespace {

constinit CuccoTestFeature g_cuccotest{};
constexpr f32 kGrabY = 99.72f;

}  // namespace

CuccoTestFeature& cuccotest_feature() noexcept { return g_cuccotest; }

void CuccoTestFeature::start() noexcept {
  Setup s{};
  s.tries_left = 3;
  s.wait.start(10);
  state_ = s;
}

void CuccoTestFeature::on_input(platform::InputArbitrator& arb) noexcept {
  if (inject_a_) {
    arb.remote_active = true;
    arb.remote_buttons |= app::btn::A;
  }
}

void CuccoTestFeature::on_frame(bool /*menu_open*/) noexcept {
  inject_a_ = false;
  std::visit(
      Overloaded{
          [](Idle&) {},
          [&](Setup& s) {
            if (!s.wait.tick())
              return;
            // Kakariko well ledge setup via position feature.
            position_feature().goto_pos_quiet(-10.0f, kGrabY + 0.5f, 20.0f);
            WaitGrab wg{};
            wg.tries_left = s.tries_left;
            wg.timeout.start(120);
            state_ = wg;
          },
          [&](WaitGrab& wg) {
            if (auto p = game::link_drawn_pos(); p.has_value() && p->y <= kGrabY) {
              inject_a_ = true;
              PollDrown pd{};
              pd.tries_left = wg.tries_left;
              pd.timeout.start(180);
              state_ = pd;
              return;
            }
            if (wg.timeout.tick()) {
              platform::log_printf("cuccotest: grab timed out");
              state_ = Idle{};
            }
          },
          [&](PollDrown& pd) {
            if (drownview_feature().telemetry().active) {
              platform::log_printf("cuccotest: drown state observed");
              state_ = Idle{};
              return;
            }
            if (pd.timeout.tick()) {
              if (pd.tries_left > 1) {
                Setup next{};
                next.tries_left = pd.tries_left - 1;
                next.wait.start(15);
                state_ = next;
              } else {
                platform::log_printf("cuccotest: finished (3 tries)");
                state_ = Idle{};
              }
            }
          },
      },
      state_);
}

void CuccoTestFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.submenu("tests", [this](app::MenuBuilder& t) {
      t.submenu("cucco tests", [this](app::MenuBuilder& m) {
        m.action("Try to Drown", [this]() noexcept { start(); });
        m.action("stop", [this]() noexcept { stop(); });
      });
    });
  });
}

}  // namespace gz::features
