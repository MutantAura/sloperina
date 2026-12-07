#include "features/debug/memview.hpp"

#include <array>
#include <cstdio>

#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "features/views/watches.hpp"
#include "game/camera.hpp"
#include "game/env.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"

namespace gz::features {

namespace {

constinit MemViewFeature g_memview{};
constexpr std::array<std::string_view, 5> kViewFormats = {
    {"byte", "halfword", "word", "float", "pointer"}};
constexpr usize kMemRows = 12;

}  // namespace

MemViewFeature& memview_feature() noexcept { return g_memview; }

void MemViewFeature::rebuild_page() noexcept {
  if (page_id_ == 0xFFFFu)
    return;
  auto& ms = app::menu_system();
  auto* page = ms.page(page_id_);
  if (!page)
    return;
  page->items.clear();

  app::MenuBuilder b(ms, page_id_);
  b.choice("view", format, kViewFormats, {});
  b.action("go to main", [this]() noexcept {
    if (auto env = game::active_env(); env.valid())
      goto_addr(env.main_base);
  });
  b.action("go to link", [this]() noexcept {
    if (uptr l = game::link_actor())
      goto_addr(l);
  });
  b.action("go to camera", [this]() noexcept {
    if (uptr c = game::active_camera())
      goto_addr(c);
  });
  b.action("go to gamedata", [this]() noexcept {
    if (auto gd = game::active_gamedata(); gd.has_value())
      goto_addr(gd->manager());
  });
  b.action("page -0x60", [this]() noexcept {
    if (base_addr_ >= 0x60u)
      base_addr_ -= 0x60u;
  });
  b.action("page +0x60", [this]() noexcept { base_addr_ += 0x60u; });

  for (usize r = 0; r < kMemRows; ++r) {
    FixedString<16> lbl{};
    lbl.append("+0x");
    lbl.append_hex(r * 8u, 2);
    b.dynamic_value(
        lbl.view(),
        [](void* ctx, StringSink& out) noexcept {
          const usize row = reinterpret_cast<usize>(ctx);
          const uptr addr = g_memview.base_addr() + row * 8u;
          const auto env = game::active_env();
          if (!env.valid() || !addr) {
            out.append("--");
            return;
          }
          std::array<char, 40> buf{};
          int n = 0;
          if (g_memview.format == 3) {
            auto a = env.mem->read<f32>(addr);
            auto b = env.mem->read<f32>(addr + 4u);
            if (a && b)
              n = std::snprintf(buf.data(), buf.size(), "%.3f  %.3f", static_cast<double>(*a),
                                static_cast<double>(*b));
          } else if (g_memview.format == 4) {
            auto p = env.mem->read_ptr(addr);
            if (p)
              n = std::snprintf(buf.data(), buf.size(), "0x%016llX",
                                static_cast<unsigned long long>(*p));
          } else {
            auto a = env.mem->read<u32>(addr);
            auto b = env.mem->read<u32>(addr + 4u);
            if (a && b)
              n = std::snprintf(buf.data(), buf.size(), "%08X %08X", static_cast<unsigned>(*a),
                                static_cast<unsigned>(*b));
          }
          if (n > 0)
            out.append({buf.data(), static_cast<usize>(n)});
          else
            out.append("????????");
        },
        reinterpret_cast<void*>(r), true, [this, r]() noexcept {
          const uptr addr = base_addr_ + r * 8u;
          if (format == 4) {
            if (auto env = game::active_env(); env.valid()) {
              if (auto p = env.mem->read_ptr(addr); p && *p >= 0x1000u)
                goto_addr(*p);
            }
          } else {
            (void)watches_feature().add_watch(addr, WatchType::Hex32, "mem");
          }
        });
  }
}

void MemViewFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("debug", [this](app::MenuBuilder& d) {
    d.submenu("memory", [this](app::MenuBuilder& m) {
      page_id_ = m.page_id();
      if (auto* p = app::menu_system().page(page_id_)) {
        p->on_enter = [this]() noexcept { rebuild_page(); };
      }
      rebuild_page();
    });
  });
}

bool MemViewFeature::on_remote(std::string_view cmd, std::string_view /*args*/,
                               StringSink& out) noexcept {
  if (cmd != "memview")
    return false;
  out.append("0x");
  out.append_hex(base_addr_, 16);
  return true;
}

}  // namespace gz::features
