#include "render/game_image.hpp"

#include <array>
#include <atomic>
#include <cstring>

#include "core/alloc.hpp"
#include "core/string.hpp"
#include "game/astc.hpp"
#include "game/romfs.hpp"
#include "platform/fs.hpp"
#include "platform/log.hpp"

namespace gz::render {

namespace {

constexpr usize kIconBytes = static_cast<usize>(kIconSizePx * kIconSizePx * 4);
constexpr u32 kBntxAstc4x4Unorm = 0x2D01u;
constexpr u32 kBntxAstc4x4Srgb = 0x2D06u;
constexpr u32 kPlatformOunc = 0x636E754Fu;  // "Ounc" (Switch 2)
constexpr u8 kCoveredAlpha = 24u;

constexpr usize kFirstRomfsIcon = static_cast<usize>(GamePic::Rupee);
constexpr usize kRomfsIconCount = kGamePicCount - kFirstRomfsIcon;

// Exact master gameimage.c RomFS icon names (content:/UI/Tex/Icon/<name>.bntx.zs).
constexpr std::array<std::string_view, kRomfsIconCount> kIconNames = {{
    "Obj_Rupee_Green",              // Rupee
    "Item_FairyBless_MP",           // Magic
    "Item_DekuStick",               // Stick
    "Item_DekuNut",                 // Nut
    "Item_DekuSeed",                // Seed
    "Item_Bomb",                    // Bomb
    "Item_Arrow_Normal",            // Arrow
    "Item_Bombchu",                 // Bombchu
    "Item_MagicBean",               // Bean
    "Item_Boomerang",               // Boomerang
    "Weapon_Range_SlingShot",       // Slingshot
    "Weapon_Range_Bow",             // Bow
    "Item_Hammer",                  // Hammer
    "Item_Arrow_Fire",              // ArrowFire
    "Item_Arrow_Ice",               // ArrowIce
    "Item_Arrow_Light",             // ArrowLight
    "Item_Hookshot",                // Hookshot
    "Item_DinFire",                 // Din
    "Item_FaroreWind",              // Farore
    "Item_NayruLove",               // Nayru
    "Item_Ocarina_Fairy",           // OcarinaFairy
    "Item_Ocarina_Time",            // OcarinaTime
    "Item_Bottle",                  // Bottle
    "Weapon_Sword_Kokiri",          // SwordKokiri
    "Weapon_Sword_Master",          // SwordMaster
    "Weapon_Sword_Giant",           // SwordGiant
    "Weapon_Shield_Deku",           // ShieldDeku
    "Weapon_Shield_Hylian",         // ShieldHylian
    "Weapon_Shield_Mirror",         // ShieldMirror
    "Armor_Adult_Goron",            // TunicGoron
    "Armor_Adult_Zora",             // TunicZora
    "Armor_Adult_HeavyBoot",        // BootsIron
    "Armor_Adult_HoverBoot",        // BootsHover
    "Armor_GlassTruth",             // Lens
    "Item_AgonyStone",              // Agony
    "Item_Token_Gerudo",            // GerudoCard
    "Armor_Child_Gauntlet_Goron",   // Bracelet
    "Armor_Adult_Gauntlet_Silver",  // Gauntlets
    "Item_Scale_Silver",            // Scale
    "Item_Token_Gold",              // Skulltula
    "Item_FairyBless_DefenseDouble",// Defense
    "Item_Wallet_Small",            // Wallet
    "Item_BombBag_Small",           // BombBag
    "Item_Quiver_Small",            // Quiver
    "Item_BulletBag_Small",         // BulletBag
    "Item_StickBag_Small",          // StickBag
    "Item_NutBag_Small",            // NutBag
    "Item_Longshot",                // Longshot
    "Weapon_Sword_BrokenGiant",     // SwordBroken
    "Weapon_Sword_Biggoron",        // SwordBiggoron
    "Armor_Adult_Gauntlet_Gold",    // GauntletsGold
    "Item_Scale_Gold",              // ScaleGold
    "Item_FairyBless_MPDouble",     // MagicDouble
    "Item_Bottle_GreenPotion",      // PotionGreen
    "Item_ScrubBusinessSeed",       // ScrubSeed
    "Armor_Child_Mask_Keaton",      // MaskKeaton
    "Armor_Child_Mask_Skull",       // MaskSkull
    "Armor_Child_Mask_Spooky",      // MaskSpooky
    "Armor_Child_Mask_Bunny",       // MaskBunny
    "Armor_Child_Mask_Goron",       // MaskGoron
    "Armor_Child_Mask_Zora",        // MaskZora
    "Armor_Child_Mask_Gerudo",      // MaskGerudo
    "Armor_Child_Mask_Truth",       // MaskTruth
    "Armor_Child_Mask_Amiibo0",     // MaskFairyKid
    "Armor_Child_Mask_Amiibo1",     // MaskPrincess
    "Item_Bottle_RedPotion",        // BottleRedPotion
    "Item_Bottle_BluePotion",       // BottleBluePotion
    "Item_Bottle_BlueFire",         // BottleBlueFire
    "Item_Bottle_Fish",             // BottleFish
    "Item_Bottle_Letter",           // BottleLetter
    "Item_Bottle_BigPoe",           // BottleBigPoe
    "Item_Bottle_Poe",              // BottlePoe
    "Item_Bottle_Bug",              // BottleBug
    "Item_Bottle_Fairy",            // BottleFairy
    "Item_Bottle_Milk",             // BottleMilk
    "Item_Bottle_HalfMilk",         // BottleHalfMilk
    "Item_WeirdEgg",                // WeirdEgg
    "Item_AlarmCucco",              // Cucco
    "Item_ZeldaLetter",             // ZeldaLetter
    "Item_PocketEgg",               // PocketEgg
    "Item_PocketCucco",             // PocketCucco
    "Item_CojiroCucco",             // Cojiro
    "Item_OddMushroom",             // OddMushroom
    "Item_OddPowder",               // OddPotion
    "Item_PoacherSaw",              // PoacherSaw
    "Item_BrokenSword",             // BrokenSword
    "Item_Prescription",            // Prescription
    "Item_EyeballFrog",             // EyeballFrog
    "Item_EyeDrop",                 // EyeDrops
    "Item_ClaimCheck",              // ClaimCheck
}};

// Priority order: decode cheats icons first so they appear immediately after boot.
constexpr std::array<GamePic, 10> kPriorityIcons = {{
    GamePic::Rupee, GamePic::Magic, GamePic::Stick, GamePic::Nut, GamePic::Seed,
    GamePic::Bomb, GamePic::Arrow, GamePic::Bombchu, GamePic::Bean, GamePic::ScrubSeed,
}};

struct IconMeta {
  std::atomic<bool> ready{false};
  std::atomic<bool> lost{false};
  std::array<f32, 4> box = {0.0f, 0.0f, 1.0f, 1.0f};
};

constinit std::array<IconMeta, kIconAtlasSlots> g_slots{};
constinit GameBuf g_icon_pixels{};
constinit bool g_init_done = false;
constinit bool g_alloc_failed = false;
constinit usize g_priority_cursor = 0;
constinit usize g_scan_cursor = 0;
constinit std::atomic<u32> g_atlas_version{0};

// Scratch accumulation buffers for 64x64 alpha-weighted downsampling (game thread only).
constinit std::array<u32, kIconSizePx * kIconSizePx * 4> g_sums{};
constinit std::array<u16, kIconSizePx * kIconSizePx> g_counts{};

u64 read_le(const u8* p, usize n) noexcept {
  u64 v = 0;
  for (usize i = 0; i < n; ++i)
    v |= static_cast<u64>(p[i]) << (8u * i);
  return v;
}

f32 clamp01(f32 v) noexcept { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

void compute_alpha_box(const u8* rgba, std::array<f32, 4>& out_box) noexcept {
  i32 x0 = kIconSizePx, y0 = kIconSizePx, x1 = 0, y1 = 0;
  for (i32 y = 0; y < kIconSizePx; ++y) {
    for (i32 x = 0; x < kIconSizePx; ++x) {
      const u8 a = rgba[(static_cast<usize>(y) * kIconSizePx + static_cast<usize>(x)) * 4u + 3u];
      if (a >= kCoveredAlpha) {
        if (x < x0) x0 = x;
        if (y < y0) y0 = y;
        if (x + 1 > x1) x1 = x + 1;
        if (y + 1 > y1) y1 = y + 1;
      }
    }
  }
  if (x1 <= x0 || y1 <= y0) {
    out_box = {0.0f, 0.0f, 1.0f, 1.0f};
  } else {
    out_box = {
        static_cast<f32>(x0) / static_cast<f32>(kIconSizePx),
        static_cast<f32>(y0) / static_cast<f32>(kIconSizePx),
        static_cast<f32>(x1) / static_cast<f32>(kIconSizePx),
        static_cast<f32>(y1) / static_cast<f32>(kIconSizePx),
    };
  }
}

// Synthesizes a crisp 64x64 Zelda heart container icon for slot 0 (GamePic::Heart).
void paint_heart_icon(u8* dst) noexcept {
  for (i32 y = 0; y < kIconSizePx; ++y) {
    for (i32 x = 0; x < kIconSizePx; ++x) {
      // Normalized heart space [-1.25..1.25], y flipped so lobes are on top.
      const f32 nx = (static_cast<f32>(x) + 0.5f - 32.0f) / 24.0f;
      const f32 ny = -(static_cast<f32>(y) + 0.5f - 34.0f) / 24.0f;
      const f32 a = nx * nx + ny * ny - 1.0f;
      const f32 f = a * a * a - nx * nx * ny * ny * ny;
      u8* px = dst + (static_cast<usize>(y) * kIconSizePx + static_cast<usize>(x)) * 4u;
      if (f <= 0.06f) {
        const f32 alpha = clamp01((0.06f - f) / 0.14f);
        const bool is_rim = (f > -0.18f);
        f32 r = is_rim ? 235.0f : 220.0f;
        f32 g = is_rim ? 195.0f : 38.0f;
        f32 b = is_rim ? 102.0f : 56.0f;
        if (!is_rim) {
          // Warm highlight on upper-left lobe.
          const f32 dx = nx + 0.36f;
          const f32 dy = ny - 0.34f;
          const f32 hi = clamp01(1.0f - (dx * dx + dy * dy) * 3.8f);
          r = r + (255.0f - r) * hi * 0.75f;
          g = g + (190.0f - g) * hi * 0.75f;
          b = b + (190.0f - b) * hi * 0.75f;
        }
        px[0] = static_cast<u8>(r);
        px[1] = static_cast<u8>(g);
        px[2] = static_cast<u8>(b);
        px[3] = static_cast<u8>(alpha * 255.0f + 0.5f);
      } else {
        px[0] = px[1] = px[2] = px[3] = 0u;
      }
    }
  }
}

void decode_astc_icon_blocks(const u8* src, u64 data_size, i32 tex_w, i32 tex_h, u8 layout0,
                             bool switch2, u8* dst_rgba) noexcept {
  const i32 blocks_w = (tex_w + 3) / 4;
  const i32 blocks_h = (tex_h + 3) / 4;
  const i32 gobs_w = (blocks_w * 16 + 63) / 64;
  const i32 gob_h = 1 << (layout0 & 7u);
  const u64 per = 512ull * static_cast<u64>(gob_h);

  std::memset(g_sums.data(), 0, sizeof(g_sums));
  std::memset(g_counts.data(), 0, sizeof(g_counts));

  std::array<u8, 64> texels{};
  for (u64 off = 0; off + 16u <= data_size; off += 16u) {
    const u64 col = (off / per) % static_cast<u64>(gobs_w);
    const u64 row = (off / per) / static_cast<u64>(gobs_w);
    const u64 gob = (off % per) / 512u;
    const u64 k = (off % 512u) / 16u;
    const i32 x16 = switch2 ? static_cast<i32>(((k >> 2) & 1u) | (((k >> 4) & 1u) << 1))
                            : static_cast<i32>(((k >> 1) & 1u) | (((k >> 4) & 1u) << 1));
    const i32 y = switch2 ? static_cast<i32>((k & 3u) | (((k >> 3) & 1u) << 2))
                          : static_cast<i32>((k & 1u) | (((k >> 2) & 3u) << 1));
    const i32 bx = static_cast<i32>(col) * 4 + x16;
    const i32 by = static_cast<i32>(row * static_cast<u64>(gob_h) + gob) * 8 + y;
    if (bx >= blocks_w || by >= blocks_h)
      continue;

    std::span<const u8, 16> blk(src + off, 16);
    if (!game::astc_decode_block_4x4(blk, texels))
      continue;

    for (i32 i = 0; i < 16; ++i) {
      const i32 px = bx * 4 + (i % 4);
      const i32 py = by * 4 + (i / 4);
      if (px >= tex_w || py >= tex_h)
        continue;
      const usize at = static_cast<usize>((py * kIconSizePx) / tex_h * kIconSizePx +
                                          (px * kIconSizePx) / tex_w);
      const u32 a = texels[static_cast<usize>(i) * 4u + 3u];
      g_sums[at * 4u + 0u] += static_cast<u32>(texels[static_cast<usize>(i) * 4u + 0u]) * a;
      g_sums[at * 4u + 1u] += static_cast<u32>(texels[static_cast<usize>(i) * 4u + 1u]) * a;
      g_sums[at * 4u + 2u] += static_cast<u32>(texels[static_cast<usize>(i) * 4u + 2u]) * a;
      g_sums[at * 4u + 3u] += a;
      ++g_counts[at];
    }
  }

  for (usize i = 0; i < static_cast<usize>(kIconSizePx * kIconSizePx); ++i) {
    const u32 cnt = g_counts[i];
    const u32 a_sum = g_sums[i * 4u + 3u];
    u8* out = dst_rgba + i * 4u;
    if (cnt == 0 || a_sum == 0) {
      out[0] = out[1] = out[2] = out[3] = 0u;
    } else {
      out[0] = static_cast<u8>((g_sums[i * 4u + 0u] + a_sum / 2u) / a_sum);
      out[1] = static_cast<u8>((g_sums[i * 4u + 1u] + a_sum / 2u) / a_sum);
      out[2] = static_cast<u8>((g_sums[i * 4u + 2u] + a_sum / 2u) / a_sum);
      out[3] = static_cast<u8>((a_sum + cnt / 2u) / cnt);
    }
  }
}

constinit GameBuf g_ctrl_buf{};
constinit ControllerPicBatch g_ctrl_batch{};
constinit std::atomic<bool> g_ctrl_ready{false};
constinit bool g_ctrl_tried = false;

bool load_controllers_from_pictures_cache() noexcept {
  auto& fs = platform::sd_fs();
  if (!fs.is_mounted() && !fs.mount())
    return false;
  constexpr std::array<std::string_view, 2> kPaths = {
      "sd:/sloperinaGZ/cache/pictures-1.0.0.bin",
      "sd:/sloperinaGZ/cache/pictures-1.1.1.bin",
  };
  for (std::string_view path : kPaths) {
    auto fh = fs.open_file(path, platform::OpenMode::Read);
    if (!fh.has_value())
      continue;
    platform::ScopedFile sf(fs, *fh);
    auto fsz = fs.file_size(*fh);
    if (!fsz.has_value() || *fsz < 1040)
      continue;
    std::array<u8, 1040> hdr{};
    auto got = fs.read_at(*fh, 0, hdr);
    if (!got.has_value() || *got < 1040u)
      continue;
    const u32 magic = static_cast<u32>(read_le(hdr.data(), 4));
    const u64 data_total = read_le(hdr.data() + 16u, 8);
    if (magic != 0x31434950u || static_cast<u64>(*fsz) < data_total + 64u)
      continue;
    const u64 hdr_size = static_cast<u64>(*fsz) - data_total;

    std::array<SharedPicDesc, 3> descs{};
    std::array<u64, 3> file_offs{};
    usize total_packed = 0;
    bool ok = true;
    for (usize i = 0; i < 3; ++i) {
      const usize rec = 32u + i * 40u;
      const u64 img_off = read_le(hdr.data() + rec + 0u, 8);
      const u64 img_sz = read_le(hdr.data() + rec + 8u, 8);
      const i32 w = static_cast<i32>(read_le(hdr.data() + rec + 16u, 4));
      const i32 h = static_cast<i32>(read_le(hdr.data() + rec + 20u, 4));
      const i32 fmt = static_cast<i32>(read_le(hdr.data() + rec + 24u, 4));
      if (w <= 0 || h <= 0 || img_sz == 0 || img_sz > (4u << 20) || img_off + img_sz > data_total) {
        ok = false;
        break;
      }
      file_offs[i] = hdr_size + img_off;
      descs[i].offset = total_packed;
      descs[i].size = img_sz;
      descs[i].width = w;
      descs[i].height = h;
      descs[i].format = fmt;
      for (usize k = 0; k < 8; ++k)
        descs[i].layout[k] = hdr[rec + 28u + k];
      for (usize k = 0; k < 4; ++k)
        descs[i].swizzle[k] = hdr[rec + 36u + k];
      total_packed = (total_packed + static_cast<usize>(img_sz) + 0xFFFu) & ~usize{0xFFFu};
    }
    if (!ok || total_packed == 0)
      continue;
    GameBuf buf = GameBuf::alloc(total_packed, 0x1000u);
    if (!buf)
      continue;
    std::memset(buf.data(), 0, buf.size());
    for (usize i = 0; i < 3; ++i) {
      auto n = fs.read_at(*fh, static_cast<i64>(file_offs[i]),
                          {buf.data() + descs[i].offset, static_cast<usize>(descs[i].size)});
      if (!n.has_value() || *n != descs[i].size) {
        ok = false;
        break;
      }
    }
    if (!ok)
      continue;
    g_ctrl_buf = std::move(buf);
    g_ctrl_batch.mem = g_ctrl_buf.data();
    g_ctrl_batch.size = g_ctrl_buf.size();
    g_ctrl_batch.pics = descs;
    g_ctrl_batch.ready = true;
    g_ctrl_ready.store(true, std::memory_order_release);
    platform::log_raw("game_image: loaded 3 controller pictures from cache");
    return true;
  }
  return false;
}

bool load_heart_from_pictures_cache(u8* dst_rgba) noexcept {
  auto& fs = platform::sd_fs();
  if (!fs.is_mounted() && !fs.mount())
    return false;
  constexpr std::array<std::string_view, 2> kPaths = {
      "sd:/sloperinaGZ/cache/pictures-1.0.0.bin",
      "sd:/sloperinaGZ/cache/pictures-1.1.1.bin",
  };
  for (std::string_view path : kPaths) {
    auto fh = fs.open_file(path, platform::OpenMode::Read);
    if (!fh.has_value())
      continue;
    platform::ScopedFile sf(fs, *fh);
    auto fsz = fs.file_size(*fh);
    if (!fsz.has_value() || *fsz < 1040)
      continue;
    std::array<u8, 1040> hdr{};
    auto got = fs.read_at(*fh, 0, hdr);
    if (!got.has_value() || *got < 1040u)
      continue;
    const u32 magic = static_cast<u32>(read_le(hdr.data(), 4));
    const u64 data_total = read_le(hdr.data() + 16u, 8);
    if (magic != 0x31434950u || static_cast<u64>(*fsz) < data_total + 64u)
      continue;
    const u64 hdr_size = static_cast<u64>(*fsz) - data_total;
    // images[8] = CollectHeartBase_00 (stride 40 bytes starting at offset 32).
    const usize rec = 32u + 8u * 40u;
    const u64 img_off = read_le(hdr.data() + rec + 0u, 8);
    const u64 img_sz = read_le(hdr.data() + rec + 8u, 8);
    const i32 w = static_cast<i32>(read_le(hdr.data() + rec + 16u, 4));
    const i32 h = static_cast<i32>(read_le(hdr.data() + rec + 20u, 4));
    const i32 fmt = static_cast<i32>(read_le(hdr.data() + rec + 24u, 4));
    const u8 layout0 = hdr[rec + 28u];
    if (fmt != 0x79 || w <= 0 || h <= 0 || img_sz == 0 || img_sz > (1u << 20))
      continue;
    GameBuf raw = GameBuf::alloc(static_cast<usize>(img_sz), 16u);
    if (!raw)
      continue;
    auto n = fs.read_at(*fh, static_cast<i64>(hdr_size + img_off), raw.span());
    if (!n.has_value() || *n != img_sz)
      continue;
    decode_astc_icon_blocks(raw.data(), img_sz, w, h, layout0, true, dst_rgba);
    return true;
  }
  return false;
}

bool decode_bntx_icon(std::span<const u8> bntx, u8* dst_rgba) noexcept {
  if (bntx.size() < 0x80u)
    return false;
  if (bntx[0] != 'B' || bntx[1] != 'N' || bntx[2] != 'T' || bntx[3] != 'X')
    return false;

  const u32 platform = static_cast<u32>(read_le(bntx.data() + 0x20u, 4));
  const u32 tex_count = static_cast<u32>(read_le(bntx.data() + 0x24u, 4));
  const u64 records_off = read_le(bntx.data() + 0x28u, 8);
  if (tex_count == 0 || records_off + 8u > bntx.size())
    return false;

  const u64 rec = read_le(bntx.data() + records_off, 8);
  if (rec + 0x80u > bntx.size())
    return false;
  if (bntx[rec] != 'B' || bntx[rec + 1] != 'R' || bntx[rec + 2] != 'T' || bntx[rec + 3] != 'I')
    return false;

  const u32 fmt = static_cast<u32>(read_le(bntx.data() + rec + 0x1Cu, 4));
  if (fmt != kBntxAstc4x4Unorm && fmt != kBntxAstc4x4Srgb)
    return false;

  const i32 tex_w = static_cast<i32>(read_le(bntx.data() + rec + 0x24u, 4));
  const i32 tex_h = static_cast<i32>(read_le(bntx.data() + rec + 0x28u, 4));
  const u8 layout0 = bntx[rec + 0x34u];
  const u64 data_size = read_le(bntx.data() + rec + 0x50u, 4);  // BRTI +0x50 is u32 image size!
  const u64 levels_off = read_le(bntx.data() + rec + 0x70u, 8);
  if (tex_w <= 0 || tex_h <= 0 || tex_w > 2048 || tex_h > 2048 || levels_off + 8u > bntx.size())
    return false;

  const u64 data_off = read_le(bntx.data() + levels_off, 8);
  if (data_off + data_size > bntx.size())
    return false;

  decode_astc_icon_blocks(bntx.data() + data_off, data_size, tex_w, tex_h, layout0,
                          platform == kPlatformOunc, dst_rgba);
  return true;
}

void load_one_icon(GamePic pic) noexcept {
  const i32 slot = game_image_icon_slot(pic);
  if (slot < 1 || slot >= kIconAtlasSlots)
    return;
  auto& meta = g_slots[static_cast<usize>(slot)];
  if (meta.ready.load(std::memory_order_acquire) || meta.lost.load(std::memory_order_acquire))
    return;

  const usize name_idx = static_cast<usize>(pic) - kFirstRomfsIcon;
  if (name_idx >= kIconNames.size()) {
    meta.lost.store(true, std::memory_order_release);
    return;
  }

  u8* dst = g_icon_pixels.data() + static_cast<usize>(slot) * kIconBytes;

  // Try SD cache first if mounted.
  auto& fs = platform::sd_fs();
  FixedString<128> cache_path(platform::kSdDir);
  cache_path.append("/cache/icon_");
  {
    auto sink = cache_path.sink();
    sink.append_int(slot);
  }
  cache_path.append(".rgba");

  if (fs.is_mounted()) {
    if (auto n = fs.read_file(cache_path.view(), {dst, kIconBytes});
        n.has_value() && *n == kIconBytes) {
      compute_alpha_box(dst, meta.box);
      meta.ready.store(true, std::memory_order_release);
      g_atlas_version.fetch_add(1u, std::memory_order_release);
      return;
    }
  }

  // Read and decompress from RomFS.
  FixedString<128> rom_path("content:/UI/Tex/Icon/");
  rom_path.append(kIconNames[name_idx]);
  rom_path.append(".bntx.zs");
  GameBuf bntx = game::romfs_read_zs(rom_path.view());
  if (!bntx || !decode_bntx_icon(bntx.span(), dst)) {
    meta.lost.store(true, std::memory_order_release);
    return;
  }

  compute_alpha_box(dst, meta.box);
  meta.ready.store(true, std::memory_order_release);
  g_atlas_version.fetch_add(1u, std::memory_order_release);

  if (fs.is_mounted()) {
    FixedString<96> dir(platform::kSdDir);
    dir.append("/cache");
    (void)fs.create_dir(platform::kSdDir);
    (void)fs.create_dir(dir.view());
    (void)fs.write_file(cache_path.view(), {dst, kIconBytes});
  }
}

}  // namespace

i32 game_image_icon_slot(GamePic pic) noexcept {
  if (pic == GamePic::Heart)
    return 0;
  const i32 idx = static_cast<i32>(pic);
  if (idx >= static_cast<i32>(kFirstRomfsIcon) && idx < static_cast<i32>(kGamePicCount)) {
    const i32 slot = 1 + (idx - static_cast<i32>(kFirstRomfsIcon));
    return slot < kIconAtlasSlots ? slot : -1;
  }
  return -1;
}

void game_image_frame() noexcept {
  if (g_alloc_failed)
    return;
  if (!g_init_done) {
    g_icon_pixels = GameBuf::alloc(static_cast<usize>(kIconAtlasSlots) * kIconBytes, 0x1000u);
    if (!g_icon_pixels) {
      g_alloc_failed = true;
      platform::log_raw("game_image: failed to allocate icon buffer");
      return;
    }
    std::memset(g_icon_pixels.data(), 0, g_icon_pixels.size());
    // Slot 0: Heart icon (decode authentic CollectHeartBase_00 from cache if present, else fallback).
    if (!load_heart_from_pictures_cache(g_icon_pixels.data()))
      paint_heart_icon(g_icon_pixels.data());
    compute_alpha_box(g_icon_pixels.data(), g_slots[0].box);
    g_slots[0].ready.store(true, std::memory_order_release);
    g_atlas_version.fetch_add(1u, std::memory_order_release);
    g_init_done = true;
    return;
  }

  if (!g_ctrl_tried) {
    g_ctrl_tried = true;
    load_controllers_from_pictures_cache();
    return;
  }

  // Decode 1 priority (cheat) icon per frame first, then remaining icons.
  while (g_priority_cursor < kPriorityIcons.size()) {
    const GamePic pic = kPriorityIcons[g_priority_cursor++];
    const i32 slot = game_image_icon_slot(pic);
    if (slot >= 0 && !g_slots[static_cast<usize>(slot)].ready.load(std::memory_order_relaxed)) {
      load_one_icon(pic);
      return;
    }
  }
  while (g_scan_cursor < kRomfsIconCount) {
    const GamePic pic = static_cast<GamePic>(kFirstRomfsIcon + g_scan_cursor++);
    const i32 slot = game_image_icon_slot(pic);
    if (slot >= 0 && !g_slots[static_cast<usize>(slot)].ready.load(std::memory_order_relaxed) &&
        !g_slots[static_cast<usize>(slot)].lost.load(std::memory_order_relaxed)) {
      load_one_icon(pic);
      return;
    }
  }
}

bool game_image_ready(GamePic pic) noexcept {
  const i32 slot = game_image_icon_slot(pic);
  if (slot < 0 || slot >= kIconAtlasSlots)
    return false;
  return g_slots[static_cast<usize>(slot)].ready.load(std::memory_order_acquire);
}

bool game_image_lost(GamePic pic) noexcept {
  const i32 slot = game_image_icon_slot(pic);
  if (slot < 0 || slot >= kIconAtlasSlots)
    return true;
  return g_slots[static_cast<usize>(slot)].lost.load(std::memory_order_acquire);
}

std::array<f32, 4> game_image_icon_box(GamePic pic) noexcept {
  const i32 slot = game_image_icon_slot(pic);
  if (slot < 0 || slot >= kIconAtlasSlots)
    return {0.0f, 0.0f, 1.0f, 1.0f};
  return g_slots[static_cast<usize>(slot)].box;
}

const u8* game_image_icon_rgba(GamePic pic) noexcept {
  const i32 slot = game_image_icon_slot(pic);
  if (slot < 0 || slot >= kIconAtlasSlots || !g_icon_pixels)
    return nullptr;
  if (!g_slots[static_cast<usize>(slot)].ready.load(std::memory_order_acquire))
    return nullptr;
  return g_icon_pixels.data() + static_cast<usize>(slot) * kIconBytes;
}

u32 game_image_atlas_version() noexcept {
  return g_atlas_version.load(std::memory_order_acquire);
}

const ControllerPicBatch* game_image_controller_batch() noexcept {
  if (!g_ctrl_ready.load(std::memory_order_acquire))
    return nullptr;
  return &g_ctrl_batch;
}

}  // namespace gz::render
