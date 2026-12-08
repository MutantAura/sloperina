#include "features/debug/actors_menu.hpp"

#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "app/ui/osk.hpp"
#include "core/containers.hpp"
#include "game/actors.hpp"
#include "game/link.hpp"

extern "C" {
#include "game/generated/actornames.h"
}

namespace gz::features {

namespace {

constinit ActorsMenuFeature g_actors_menu{};

bool contains_ci(std::string_view hay, std::string_view needle) noexcept {
  if (needle.empty())
    return true;
  if (needle.size() > hay.size())
    return false;
  auto lower = [](char c) noexcept -> char {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
  };
  for (usize i = 0; i + needle.size() <= hay.size(); ++i) {
    bool ok = true;
    for (usize j = 0; j < needle.size(); ++j) {
      if (lower(hay[i + j]) != lower(needle[j])) {
        ok = false;
        break;
      }
    }
    if (ok)
      return true;
  }
  return false;
}

}  // namespace

ActorsMenuFeature& actors_menu_feature() noexcept { return g_actors_menu; }

bool ActorsMenuFeature::spawn_near_link(std::string_view actor_name,
                                        bool own_and_calm_horse) noexcept {
  auto pos = game::link_drawn_pos();
  if (!pos.has_value())
    return false;
  Vec3 target = *pos;
  if (auto f = game::link_facing(); f.has_value()) {
    target.x += static_cast<f32>(f->fx) * 3.0f;
    target.z += static_cast<f32>(f->fz) * 3.0f;
  }
  if (own_and_calm_horse) {
    if (pending_spawn_handle_)
      game::actor_spawn_cancel(pending_spawn_handle_);
    pending_calm_horse_ = true;
    return game::actor_spawn_handle(actor_name, target, 0.0f, pending_spawn_handle_);
  }
  return game::actor_spawn(actor_name, target, 0.0f);
}

void ActorsMenuFeature::on_frame(bool /*menu_open*/) noexcept {
  if (pending_spawn_handle_) {
    uptr spawned = 0;
    const auto res = game::actor_spawn_poll(pending_spawn_handle_, spawned);
    if (res == game::SpawnPollResult::Made && spawned && pending_calm_horse_) {
      (void)game::actor_own_horse(spawned);
      (void)game::actor_calm_horse(spawned);
      pending_calm_horse_ = false;
    } else if (res == game::SpawnPollResult::Failed) {
      pending_calm_horse_ = false;
    }
  }
}

void ActorsMenuFeature::rebuild_live_page() noexcept {
  if (live_page_id_ == 0xFFFFu)
    return;
  auto& ms = app::menu_system();
  auto* page = ms.page(live_page_id_);
  if (!page)
    return;
  page->items.clear();

  app::MenuBuilder b(ms, live_page_id_);
  static constinit FixedString<48> s_live_names[24]{};
  std::array<game::ActorNear, 32> near{};
  const usize n = game::actors_near(40.0f, near);
  for (usize i = 0; i < n && i < 24; ++i) {
    const uptr ptr = near[i].ptr;
    s_live_names[i].assign(near[i].name.view());
    b.action(s_live_names[i].view(), [ptr]() noexcept { (void)game::actor_kill(ptr); });
  }
  b.back("return");
}

void ActorsMenuFeature::rebuild_search_page() noexcept {
  if (search_page_id_ == 0xFFFFu)
    return;
  auto& ms = app::menu_system();
  auto* page = ms.page(search_page_id_);
  if (!page)
    return;
  page->items.clear();

  app::MenuBuilder b(ms, search_page_id_);
  b.action("filter...", [this]() noexcept {
    app::ui::open_text_input("actor filter", filter_.view(), 31, false, [this]() noexcept {
      filter_.assign(app::ui::osk().text());
      rebuild_search_page();
    });
  });

  int shown = 0;
  for (int i = 0; i < actor_names_count && shown < 20; ++i) {
    const std::string_view nm(actor_names[i]);
    if (!contains_ci(nm, filter_.view()))
      continue;
    const char* raw = actor_names[i];
    b.action(nm, [this, raw]() noexcept { (void)spawn_near_link(raw); });
    ++shown;
  }
  b.back("return");
}

void ActorsMenuFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.submenu("actors", [this](app::MenuBuilder& m) {
      m.submenu("quick spawn", [this](app::MenuBuilder& qs) {
        qs.action("Cucco", [this]() noexcept { (void)spawn_near_link("Animal_Kokko_00"); });
        qs.action("Epona (owned)",
                  [this]() noexcept { (void)spawn_near_link("Animal_Horse_Epona", true); });
        qs.action("Bomb", [this]() noexcept { (void)spawn_near_link("Weapon_Bomb_00"); });
      });
      m.submenu("spawn by name", [this](app::MenuBuilder& sm) {
        search_page_id_ = sm.page_id();
        if (auto* p = app::menu_system().page(search_page_id_)) {
          p->on_enter = [this]() noexcept { rebuild_search_page(); };
        }
      });
      m.submenu("nearby actors (kill)", [this](app::MenuBuilder& lm) {
        live_page_id_ = lm.page_id();
        if (auto* p = app::menu_system().page(live_page_id_)) {
          p->on_enter = [this]() noexcept { rebuild_live_page(); };
        }
      });
    });
  });
}

bool ActorsMenuFeature::on_remote(std::string_view cmd, std::string_view args,
                                  StringSink& out) noexcept {
  if (cmd == "spawn" && !args.empty()) {
    out.append(spawn_near_link(args) ? "ok" : "err");
    return true;
  }
  return false;
}

}  // namespace gz::features
