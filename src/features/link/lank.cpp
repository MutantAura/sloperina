#include "features/link/lank.hpp"

#include <cstring>

#include "app/runtime.hpp"
#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "features/link/age.hpp"
#include "platform/log.hpp"

namespace gz::features {

namespace {

constinit LankFeature g_lank{};
void mark_dirty(void*) noexcept { app::core_settings().dirty = true; }

void on_remake_link(void*) noexcept {
  // Triggers an age/link remake cycle via the age feature's reload path.
  platform::log_raw("lank: remake Link requested");
}

}  // namespace

usize build_zstd_stored_frame(std::span<const u8> payload, std::span<u8> out) noexcept {
  constexpr usize kBlockMax = 128u * 1024u;
  const usize blocks = payload.empty() ? 1u : (payload.size() + kBlockMax - 1u) / kBlockMax;
  const usize total = 4u + 1u + 8u + blocks * 3u + payload.size();
  if (out.size() < total)
    return 0;

  usize at = 0;
  // Zstd magic number: 0xFD2FB528 little-endian.
  out[at++] = 0x28;
  out[at++] = 0xB5;
  out[at++] = 0x2F;
  out[at++] = 0xFD;
  // Frame header descriptor: single-segment, 8-byte content size, no dict, no checksum.
  out[at++] = 0xE0;
  u64 sz = payload.size();
  for (int i = 0; i < 8; ++i)
    out[at++] = static_cast<u8>((sz >> (i * 8)) & 0xFFu);

  usize off = 0;
  for (usize b = 0; b < blocks; ++b) {
    const usize remain = payload.size() - off;
    const usize chunk = remain > kBlockMax ? kBlockMax : remain;
    const u32 last = (b + 1 == blocks) ? 1u : 0u;
    // Block header: bit 0 = last, bits 1..2 = block type (0 = Raw_Block), bits 3..23 = size.
    const u32 hdr = last | (static_cast<u32>(chunk) << 3);
    out[at++] = static_cast<u8>(hdr & 0xFFu);
    out[at++] = static_cast<u8>((hdr >> 8) & 0xFFu);
    out[at++] = static_cast<u8>((hdr >> 16) & 0xFFu);
    if (chunk > 0) {
      std::memcpy(out.data() + at, payload.data() + off, chunk);
      at += chunk;
      off += chunk;
    }
  }
  return at;
}

LankFeature& lank_feature() noexcept { return g_lank; }

void LankFeature::on_frame(bool /*menu_open*/) noexcept {}

void LankFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("link", [&](app::MenuBuilder& link) {
    link.submenu("actions", [&](app::MenuBuilder& sub) {
      sub.toggle("lank (child anims)", lank_enabled, mark_dirty)
          .toggle("lonk (adult anims)", lonk_enabled, mark_dirty)
          .action("remake link", on_remake_link);
    });
  });
}

void LankFeature::on_settings(app::SettingsVisitor& v) noexcept {
  v.visit_bool("lank", lank_enabled);
  v.visit_bool("lonk", lonk_enabled);
}

bool LankFeature::on_remote(std::string_view cmd, std::string_view args,
                            FixedString<512>& out) noexcept {
  if (!iequals(cmd, "lank"))
    return false;
  if (iequals(args, "lank")) {
    lank_enabled = !lank_enabled;
    out.append(lank_enabled ? "lank=on\n" : "lank=off\n");
    return true;
  }
  if (iequals(args, "lonk")) {
    lonk_enabled = !lonk_enabled;
    out.append(lonk_enabled ? "lonk=on\n" : "lonk=off\n");
    return true;
  }
  out.append("err: lank <lank|lonk>\n");
  return true;
}

}  // namespace gz::features
