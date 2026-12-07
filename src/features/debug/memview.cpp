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
      [](void*, StringSink& out) noexcept {
        char buf[24]{};
        std::snprintf(buf, sizeof(buf), "0x%010llX",
                      static_cast<unsigned long long>(g_memview.base_addr()));
        out.append(buf);
      },
      nullptr, false);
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
        [](void* ctx, StringSink& out) noexcept {
          const usize row = reinterpret_cast<usize>(ctx);
          const uptr addr = g_memview.base_addr() + row * 8u;
          const auto env = game::active_env();
          if (!env.valid() || !addr) {
            out.append("--");
            return;
          }
          std::array<char, 48> buf{};
          int n = 0;
          if (g_memview.format == 0) {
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
              n = std::snprintf(buf.data(), buf.size(), "%02x %02x %02x %02x %02x %02x %02x %02x",
                                bytes[0], bytes[1], bytes[2], bytes[3], bytes[4], bytes[5],
                                bytes[6], bytes[7]);
            }
          } else if (g_memview.format == 1) {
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
              n = std::snprintf(buf.data(), buf.size(), "%04x %04x %04x %04x", h[0], h[1], h[2],
                                h[3]);
            }
          } else if (g_memview.format == 3) {
            auto a = env.mem->read<f32>(addr);
            auto b = env.mem->read<f32>(addr + 4u);
            if (a && b)
              n = std::snprintf(buf.data(), buf.size(), "%.4g  %.4g", static_cast<double>(*a),
                                static_cast<double>(*b));
          } else if (g_memview.format == 4) {
            auto p = env.mem->read_ptr(addr);
            if (p)
              n = std::snprintf(buf.data(), buf.size(), "0x%010llx",
                                static_cast<unsigned long long>(*p));
          } else {
            auto a = env.mem->read<u32>(addr);
            auto b = env.mem->read<u32>(addr + 4u);
            if (a && b)
              n = std::snprintf(buf.data(), buf.size(), "%08x %08x", static_cast<unsigned>(*a),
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
