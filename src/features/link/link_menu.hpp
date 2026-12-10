#pragma once

#include "app/feature.hpp"

namespace gz::features {

// Inventory, equipment, quest items, songs, dungeon items, masks, and bottles (data_items..).
class InventoryFeature final : public app::Feature {
 public:
  constexpr InventoryFeature() noexcept = default;

  std::string_view name() const noexcept override { return "inventory"; }
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;
};

extern constinit InventoryFeature g_inventory;
inline InventoryFeature& inventory_feature() noexcept { return g_inventory; }

}  // namespace gz::features
