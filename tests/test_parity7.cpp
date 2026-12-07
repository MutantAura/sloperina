#include <array>
#include <cassert>
#include <cstdio>

#include "app/binds.hpp"
#include "app/feature.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "app/ui/osk.hpp"
#include "render/game_font.hpp"
#include "render/ui_shader.hpp"

using namespace gz;

int main() {
  // 1. OSK typing, shift, backspace, confirm.
  app::ui::OskState osk{};
  osk.open("name memfile", "slot");
  assert(osk.active());
  assert(osk.text() == "slot");

  // Row 1 Col 0 is 'q'; toggle shift -> 'Q', press A -> "slotQ".
  assert(osk.update(app::btn::Y) == app::ui::OskResult::Active);
  assert(osk.update(app::btn::A) == app::ui::OskResult::Active);
  assert(osk.text() == "slotQ");

  // Backspace with X -> "slot".
  assert(osk.update(app::btn::X) == app::ui::OskResult::Active);
  assert(osk.text() == "slot");

  // Render onto TextPanel.
  render::TextPanel panel{};
  osk.render(panel);
  assert(panel.visible && panel.cols > 0 && panel.rows > 0);

  // Confirm with Plus.
  assert(osk.update(app::btn::Plus) == app::ui::OskResult::Confirmed);
  assert(!osk.active());

  // 2. BNSH shader header parser.
  std::array<u8, 0x60> bnsh{};
  bnsh[0] = 'B'; bnsh[1] = 'N'; bnsh[2] = 'S'; bnsh[3] = 'H';
  bnsh[8] = 0x02; bnsh[9] = 0x01;
  bnsh[0x20] = 'G'; bnsh[0x21] = 'R'; bnsh[0x22] = 'S'; bnsh[0x23] = 'C';
  bnsh[0x30] = 4;  // 4 variations
  auto info = render::parse_bnsh_header(bnsh);
  assert(info.has_value());
  assert(info->version == 0x0102u);
  assert(info->variation_count == 4u);
  assert(info->control_offset == 0x20u);

  // 3. GameFont signature validation + metrics.
  render::GameFont font{};
  std::array<u8, 16> ttf{};
  ttf[0] = 0x00; ttf[1] = 0x01; ttf[2] = 0x00; ttf[3] = 0x00;
  assert(font.load(ttf, 24.0f));
  render::GlyphMetrics gm{};
  assert(font.measure_glyph('A', gm));
  assert(gm.advance > 0 && gm.y1 == 24);

  // 4. MenuBuilder::submenu deduplication & master 10-category root structure + close.
  auto& ms = app::menu_system();
  ms.reset();
  app::MenuBuilder root(ms, ms.root_page());
  auto noop = [](app::MenuBuilder&) {};
  root.submenu("link", noop)
      .submenu("warps", noop)
      .submenu("scene", noop)
      .submenu("cheats", noop)
      .submenu("inventory", noop)
      .submenu("watches", noop)
      .submenu("save / memfile management", noop)
      .submenu("debug", noop)
      .submenu("settings", noop)
      .submenu("about", noop);
  for (app::Feature* f : app::feature_registry()) {
    if (f)
      f->on_menu(root);
  }
  root.back("close");
  ms.finalize_pages();

  auto* rp = ms.page(ms.root_page());
  assert(rp != nullptr);
  assert(rp->items.size() == 11u);  // 10 master categories + close
  assert(rp->items[6].label == "save / memfile management");
  assert(rp->items[9].label == "about");
  assert(std::holds_alternative<app::BackData>(rp->items[10].data) &&
         rp->items[10].label == "close");
  int link_count = 0;
  for (const auto& it : rp->items) {
    if (it.label == "link")
      ++link_count;
  }
  assert(link_count == 1);

  // 5. Button glyph mapping for External font.
  assert(render::button_index_to_glyph(app::btn_idx::R) == render::glyph::kBtnR);
  assert(render::button_index_to_glyph(app::btn_idx::RsDown) == render::glyph::kRStickDown);
  assert(render::button_index_to_glyph(app::btn_idx::L) == render::glyph::kBtnL);

  std::printf("test_parity7: all checks passed (OSK + BNSH + GameFont + master 10-category menu)\n");
  return 0;
}
