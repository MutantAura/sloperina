#pragma once

#include "app/feature.hpp"
#include "core/types.hpp"

namespace gz::features {

enum class MemViewFormat : i32 {
  Byte = 0,
  Halfword = 1,
  Word = 2,
  Float = 3,
  Pointer = 4,
};

class MemViewFeature final : public app::Feature {
 public:
  constexpr MemViewFeature() noexcept = default;

  std::string_view name() const noexcept override { return "memview"; }
  void on_menu(app::MenuBuilder& root) noexcept override;
  bool on_remote(std::string_view cmd, std::string_view args, StringSink& out) noexcept override;

  void goto_addr(uptr addr) noexcept { base_addr_ = addr & ~uptr{7u}; }
  // Shows debug > memory at `addr` in `view`.
  void open_at(uptr addr, MemViewFormat view) noexcept;
  uptr base_addr() const noexcept { return base_addr_; }

  MemViewFormat format = MemViewFormat::Word;

 private:
  void rebuild_page() noexcept;

  uptr base_addr_ = 0;
  u16 page_id_ = 0xFFFFu;
};

MemViewFeature& memview_feature() noexcept;

}  // namespace gz::features
