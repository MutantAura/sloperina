#include <array>
#include <cassert>
#include <cstdio>

#include "app/binds.hpp"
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

  std::printf("test_parity7: all checks passed (OSK + BNSH parser + GameFont)\n");
  return 0;
}
