#include <cassert>
#include <cstdio>
#include <cstring>

#include "app/binds.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "app/ui/menu.hpp"
#include "fakes/fake_fs.hpp"
#include "render/cpu_ui.hpp"
#include "render/nvn_types.hpp"

using namespace gz;
using namespace gz::app;

int main() {
  // 1. Settings round-trip via FakeFileSystem.
  test::FakeFileSystem fs;
  core_settings().menu_scale = 3;
  core_settings().frame_advance = true;
  binds().set_mask(Command::MenuOpen, btn::L | btn::R);

  assert(save_settings(fs).has_value());
  const auto saved = fs.read_text(kSettingsPath);
  assert(saved.find("menu_scale=3") != std::string::npos);
  assert(saved.find("frame_advance=1") != std::string::npos);

  // Reset and reload.
  core_settings().menu_scale = 1;
  core_settings().frame_advance = false;
  binds().reset_defaults();
  assert(load_settings(fs).has_value());
  assert(core_settings().menu_scale == 3);
  assert(core_settings().frame_advance == true);
  assert(binds().mask(Command::MenuOpen) == (btn::L | btn::R));

  // 2. Declarative MenuBuilder + navigation + CPU rasterizer across NVN formats.
  auto& ms = menu_system();
  ms.reset();
  bool flag = false;
  i32 num = 2;
  MenuBuilder root(ms, ms.root_page());
  root.toggle("test toggle", flag).int_range("scale", num, 1, 3, 1);

  ms.set_open(true);
  ms.handle_input(0, true, false);  // toggle item 0
  assert(flag == true);
  ms.handle_input(btn::DDown, false, false);
  ms.handle_input(btn::DRight, false, false);
  assert(num == 3);

  render::TextPanel panel{};
  ms.render(panel, 2);
  assert(panel.visible && panel.cols > 0 && panel.rows > 0);

  std::vector<u8> pixels(1024 * 1024 * 8, 0);
  for (int fmt : {render::kNvnFmtRgba8, render::kNvnFmtRgba8Srgb, render::kNvnFmtRgb10A2, render::kNvnFmtRgba16F}) {
    auto sz = render::rasterize_panel(panel, fmt, pixels.data(), pixels.size());
    assert(sz.w > 0 && sz.h > 0);
  }
  // Unsupported format rejected cleanly.
  auto bad = render::rasterize_panel(panel, 999, pixels.data(), pixels.size());
  assert(bad.w == 0 && bad.h == 0);

  std::printf("test_settings: all checks passed\n");
  return 0;
}
