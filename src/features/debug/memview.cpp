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
constexpr std::array<std::string_view, kMemRows> kRowOffsets = {
    {"+0x00", "+0x08", "+0x10", "+0x18", "+0x20", "+0x28",
     "+0x30", "+0x38", "+0x40", "+0x48", "+0x50", "+0x58"}};

}  // namespace

MemViewFeature& memview_feature() noexcept { return g_memview; }

void MemViewFeature::rebuild_page() noexcept {
  if (page_id_ == 0xFFFFu)
    return;
  auto& ms = app::menu_system();
  auto* page = ms.page(page_id_);
  if (!page)
    return;
  const usize saved_cursor = page->cursor;
  page->items.clear();

  if (base_addr_ == 0) {
    if (auto env = game::active_env(); env.valid())
      base_addr_ = env.main_base;
  }

  app::MenuBuilder b(ms, page_id_);
  b.dynamic_value(
      "address",
      [this](StringSink& out) noexcept {
        out.append("0x");
        out.append_hex_padded(base_addr_, 10);
      },
      false);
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
    b.dynamic_value(
        kRowOffsets[r],
        [this, r](StringSink& out) noexcept {
          const uptr addr = base_addr_ + r * 8u;
          const auto env = game::active_env();
          if (!env.valid() || !addr) {
            out.append("--");
            return;
          }
          const usize before = out.size();
          if (format == MemViewFormat::Byte) {
            // byte: 8 bytes
            u8 bytes[8]{};
            bool ok = true;
            for (usize i = 0; i < 8; ++i) {
              auto v = env.mem->read<u8>(addr + i);
              if (!v) {
                ok = false;
                break;
              }
              bytes[i] = *v;
            }
            if (ok) {
              for (usize i = 0; i < 8; ++i) {
                if (i > 0)
                  out.push_back(' ');
                out.append_hex_padded(bytes[i], 2, false);
              }
            }
          } else if (format == MemViewFormat::Halfword) {
            // halfword: 4 x u16
            u16 h[4]{};
            bool ok = true;
            for (usize i = 0; i < 4; ++i) {
              auto v = env.mem->read<u16>(addr + i * 2u);
              if (!v) {
                ok = false;
                break;
              }
              h[i] = *v;
            }
            if (ok) {
              for (usize i = 0; i < 4; ++i) {
                if (i > 0)
                  out.push_back(' ');
                out.append_hex_padded(h[i], 4, false);
              }
            }
          } else if (format == MemViewFormat::Float) {
            auto a = env.mem->read<f32>(addr);
            auto b = env.mem->read<f32>(addr + 4u);
            if (a && b) {
              std::array<char, 48> buf{};
              const int n = std::snprintf(buf.data(), buf.size(), "%.4g  %.4g",
                                          static_cast<double>(*a), static_cast<double>(*b));
              if (n > 0)
                out.append({buf.data(), static_cast<usize>(n)});
            }
          } else if (format == MemViewFormat::Pointer) {
            if (auto p = env.mem->read_ptr(addr)) {
              out.append("0x");
              out.append_hex_padded(*p, 10, false);
            }
          } else {
            auto a = env.mem->read<u32>(addr);
            auto b = env.mem->read<u32>(addr + 4u);
            if (a && b) {
              out.append_hex_padded(*a, 8, false);
              out.push_back(' ');
              out.append_hex_padded(*b, 8, false);
            }
          }
          if (out.size() == before)
            out.append("????????");
        },
        true, [this, r]() noexcept {
          const uptr addr = base_addr_ + r * 8u;
          if (format == MemViewFormat::Pointer) {
            if (auto env = game::active_env(); env.valid()) {
              if (auto p = env.mem->read_ptr(addr); p && *p >= 0x1000u)
                goto_addr(*p);
            }
          } else {
            (void)watches_feature().add_watch(addr, WatchType::Hex32, "mem");
          }
        })
        .hint("{bind_select}: add watch (or follow pointer)");
  }
  b.back("return");
  ms.refresh_page(page_id_);
  if (!page->items.empty())
    page->cursor = saved_cursor < page->items.size() ? saved_cursor : (page->items.size() - 1);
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
