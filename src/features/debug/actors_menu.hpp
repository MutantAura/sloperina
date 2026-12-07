#pragma once

#include "app/feature.hpp"
#include "core/string.hpp"
#include "core/types.hpp"

namespace gz::features {

class ActorsMenuFeature final : public app::Feature {
 public:
  constexpr ActorsMenuFeature() noexcept = default;

  std::string_view name() const noexcept override { return "actors_menu"; }
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  bool spawn_near_link(std::string_view actor_name, bool own_and_calm_horse = false) noexcept;

 private:
  void rebuild_live_page() noexcept;
  void rebuild_search_page() noexcept;

  u16 live_page_id_ = 0xFFFFu;
  u16 search_page_id_ = 0xFFFFu;
  FixedString<32> filter_{};
  uptr pending_spawn_handle_ = 0;
  bool pending_calm_horse_ = false;
};

ActorsMenuFeature& actors_menu_feature() noexcept;

}  // namespace gz::features
