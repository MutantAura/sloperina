#include "features/views/drownview.hpp"

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/containers.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "render/overlay3d.hpp"

namespace gz::features {

namespace {

constinit DrownViewFeature g_drownview{};

bool is_drownable_animal(std::string_view name) noexcept {
  return (name.size() >= 12 && name.substr(0, 12) == "Animal_Kokko") ||
         (name.size() >= 10 && name.substr(0, 10) == "Animal_Dog") ||
         (name.size() >= 12 && name.substr(0, 12) == "Animal_Horse");
}

}  // namespace

DrownViewFeature& drownview_feature() noexcept { return g_drownview; }

void DrownViewFeature::on_frame(bool /*menu_open*/) noexcept {
  telem_ = DrownTelemetry{};
  const auto env = game::active_env();
  if (!env.valid())
    return;

  FixedVec<game::ActorInfo, 128> actors{};
  (void)game::collect_actors(actors);
  for (usize i = 0; i < actors.size(); ++i) {
    const auto& a = actors[i];
    if (!is_drownable_animal(a.name.view()))
      continue;
    telem_.active = true;
    f32 home[3]{};
    if (env.mem->read_bytes(a.ptr + 0x2ECu, {reinterpret_cast<u8*>(home), sizeof(home)})) {
      telem_.respawn_pos = {home[0], home[1], home[2]};
      telem_.has_respawn_pos = true;
    }
    break;
  }
}

void DrownViewFeature::on_overlay(render::Overlay3D& ov) noexcept {
  if (!shown)
    return;
  if (telem_.has_respawn_pos) {
    ov.ring({telem_.respawn_pos.x, telem_.respawn_pos.y + 0.08f, telem_.respawn_pos.z}, 0.75f, 20,
            0xCC40A0FFu, !xray, 2.0f, xray);
    ov.label({telem_.respawn_pos.x, telem_.respawn_pos.y + 0.8f, telem_.respawn_pos.z}, "respawn",
             0xFF80D0FFu);
  }
}

void DrownViewFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("scene", [this](app::MenuBuilder& v) {
    v.submenu("drown view", [this](app::MenuBuilder& m) {
      m.toggle("show drown view", shown);
      m.toggle("lock drown state", locked_);
      m.toggle("draw through walls", xray);
    });
  });
}

void DrownViewFeature::on_settings(app::SettingsVisitor& s) noexcept {
  s.visit("drownview_shown", shown);
  s.visit("drownview_xray", xray);
}

bool DrownViewFeature::on_remote(std::string_view cmd, std::string_view args,
                                 StringSink& out) noexcept {
  if (cmd == "drown") {
    if (args == "on" || args == "1")
      shown = true;
    else if (args == "off" || args == "0")
      shown = false;
    out.append(shown ? "on" : "off");
    return true;
  }
  if (cmd == "aidump") {
    out.append(telem_.active ? "active" : "none");
    return true;
  }
  return false;
}

}  // namespace gz::features
