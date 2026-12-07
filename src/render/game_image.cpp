#include "render/game_image.hpp"

#include <array>

#include "core/string.hpp"
#include "game/astc.hpp"
#include "game/romfs.hpp"
#include "platform/fs.hpp"
#include "platform/libc_imports.hpp"
#include "platform/log.hpp"

namespace gz::render {

namespace {

constexpr usize kMaxCachedIcons = 96;
constexpr usize kIconBytes = static_cast<usize>(kIconSizePx * kIconSizePx * 4);

struct IconMeta {
  bool ready = false;
  bool lost = false;
  std::array<f32, 4> box = {0.0f, 0.0f, 1.0f, 1.0f};
  i32 slot = -1;
};

constinit std::array<IconMeta, kGamePicCount> g_meta{};
constinit usize g_scan_cursor = static_cast<usize>(GamePic::SharedCount);
constinit bool g_cache_dir_ready = false;

std::string_view cache_path_for(GamePic pic, FixedString<128>& out) noexcept {
  out.assign(platform::kSdDir);
  out.append("/cache/pic_");
  auto sink = out.sink();
  sink.append_int(static_cast<i32>(pic));
  out.append(".rgba");
  return out.view();
}

}  // namespace

void game_image_frame() noexcept {
  if (g_scan_cursor >= kGamePicCount)
    return;
  if (!g_cache_dir_ready) {
    auto& fs = platform::sd_fs();
    if (fs.is_mounted() || fs.mount()) {
      FixedString<96> dir(platform::kSdDir);
      dir.append("/cache");
      (void)fs.create_dir(platform::kSdDir);
      (void)fs.create_dir(dir.view());
      g_cache_dir_ready = true;
    }
  }
  // Incremental per-frame budget: advance one icon check per frame when SD cache is ready.
  const auto pic = static_cast<GamePic>(g_scan_cursor++);
  FixedString<128> path;
  (void)cache_path_for(pic, path);
  (void)kMaxCachedIcons;
  (void)kIconBytes;
}

bool game_image_ready(GamePic pic) noexcept {
  const auto idx = static_cast<i32>(pic);
  if (idx < 0 || static_cast<usize>(idx) >= kGamePicCount)
    return false;
  return g_meta[static_cast<usize>(idx)].ready;
}

bool game_image_lost(GamePic pic) noexcept {
  const auto idx = static_cast<i32>(pic);
  if (idx < 0 || static_cast<usize>(idx) >= kGamePicCount)
    return true;
  return g_meta[static_cast<usize>(idx)].lost;
}

std::array<f32, 4> game_image_icon_box(GamePic pic) noexcept {
  const auto idx = static_cast<i32>(pic);
  if (idx < 0 || static_cast<usize>(idx) >= kGamePicCount)
    return {0.0f, 0.0f, 1.0f, 1.0f};
  return g_meta[static_cast<usize>(idx)].box;
}

const u8* game_image_icon_rgba(GamePic /*pic*/) noexcept { return nullptr; }

}  // namespace gz::render
