#pragma once

#include "app/feature.hpp"

namespace gz::features {

// Inventory, equipment, quest items, songs, dungeon items, masks, and bottles (data_items..).
class InventoryFeature final : public app::Feature {
 public:
  void on_frame(bool menu_open) noexcept override;
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool remote_button(std::string_view args, StringSink& out) noexcept;
  bool remote_equip(std::string_view args, StringSink& out) noexcept;
  bool remote_give(std::string_view args, StringSink& out) noexcept;
  bool remote_remove(std::string_view args, StringSink& out) noexcept;
};

extern constinit InventoryFeature g_inventory;

}  // namespace gz::features
