#pragma once

#include <array>
#include <string_view>

#include "core/types.hpp"

namespace gz::render {

// Matches master gameimage.h picture & item icon IDs.
enum class GamePic : i32 {
  None = -1,
  Pro = 0,
  Grip,
  Console,
  CursorLine,
  CursorGlow,
  Line,
  ScrollBar,
  ScrollBase,
  Heart,
  GaugeBase,
  GaugeFrame,
  GaugeFill,
  GaugeShadow,
  Plate,
  PlateRim,
  SharedCount,

  Rupee = SharedCount,
  Magic,
  Stick,
  Nut,
  Seed,
  Bomb,
  Arrow,
  Bombchu,
  Bean,
  Boomerang,
  Slingshot,
  Bow,
  Hammer,
  ArrowFire,
  ArrowIce,
  ArrowLight,
  Hookshot,
  Din,
  Farore,
  Nayru,
  OcarinaFairy,
  OcarinaTime,
  Bottle,
  SwordKokiri,
  SwordMaster,
  SwordGiant,
  ShieldDeku,
  ShieldHylian,
  ShieldMirror,
  TunicGoron,
  TunicZora,
  BootsIron,
  BootsHover,
  Lens,
  Agony,
  GerudoCard,
  Bracelet,
  Gauntlets,
  Scale,
  Skulltula,
  Defense,
  Wallet,
  BombBag,
  Quiver,
  BulletBag,
  StickBag,
  NutBag,
  Longshot,
  SwordBroken,
  SwordBiggoron,
  GauntletsGold,
  ScaleGold,
  MagicDouble,
  PotionGreen,
  ScrubSeed,
  MaskKeaton,
  MaskSkull,
  MaskSpooky,
  MaskBunny,
  MaskGoron,
  MaskZora,
  MaskGerudo,
  MaskTruth,
  MaskFairyKid,
  MaskPrincess,
  BottleRedPotion,
  BottleBluePotion,
  BottleBlueFire,
  BottleFish,
  BottleLetter,
  BottleBigPoe,
  BottlePoe,
  BottleBug,
  BottleFairy,
  BottleMilk,
  BottleHalfMilk,
  WeirdEgg,
  Cucco,
  ZeldaLetter,
  PocketEgg,
  PocketCucco,
  Cojiro,
  OddMushroom,
  OddPotion,
  PoacherSaw,
  BrokenSword,
  Prescription,
  EyeballFrog,
  EyeDrops,
  ClaimCheck,
  Count,
};

inline constexpr usize kGamePicCount = static_cast<usize>(GamePic::Count);
inline constexpr i32 kIconSizePx = 64;

// Advances incremental RomFS/SD-cache loading on the game thread (a few ms per frame).
void game_image_frame() noexcept;

// True if `pic` has been decoded and is ready for GPU upload/drawing.
bool game_image_ready(GamePic pic) noexcept;

// True if `pic` could not be loaded (menu leaves no blank slot for it).
bool game_image_lost(GamePic pic) noexcept;

// Normalized alpha bounding box [x0, y0, x1, y1] of a loaded icon slot.
std::array<f32, 4> game_image_icon_box(GamePic pic) noexcept;

// Returns the 64x64 RGBA8 pixels of a loaded icon, or nullptr if not yet loaded.
const u8* game_image_icon_rgba(GamePic pic) noexcept;

}  // namespace gz::render
