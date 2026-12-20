#pragma once

#include <array>
#include <string_view>

#include "core/types.hpp"

namespace gz::render {

// Non-translatable internal asset lists: drive both enum GamePic and kPicNames in game_image.cpp.
#define GZ_SHARED_PICS(X)                 \
  X(Pro, "Controller_Pro")                \
  X(Grip, "Controller_Grip")              \
  X(Console, "Controller_Console")        \
  X(CursorLine, "OptionBtnThinCursorLine_00") \
  X(CursorGlow, "OptionBtnThinCursorGlow_00") \
  X(Line, "SystemLine_00")                \
  X(ScrollBar, "ScrollBar_00")            \
  X(ScrollBase, "ScrollBarBase_00")       \
  X(Heart, "CollectHeartBase_00")         \
  X(GaugeBase, "MpGaugeBase_00")          \
  X(GaugeFrame, "MpGaugeBaseFrame_00")    \
  X(GaugeFill, "MpGaugeCenter_00")        \
  X(GaugeShadow, "MpGaugeSh_00")          \
  X(Plate, "NumBaseMiniGame_00")          \
  X(PlateRim, "NumBaseMiniGameDeco_00")

#define GZ_ICON_PICS(X)                         \
  X(Rupee, "Obj_Rupee_Green")                   \
  X(Magic, "Item_FairyBless_MP")                \
  X(Stick, "Item_DekuStick")                    \
  X(Nut, "Item_DekuNut")                        \
  X(Seed, "Item_DekuSeed")                      \
  X(Bomb, "Item_Bomb")                          \
  X(Arrow, "Item_Arrow_Normal")                 \
  X(Bombchu, "Item_Bombchu")                    \
  X(Bean, "Item_MagicBean")                     \
  X(Boomerang, "Item_Boomerang")                \
  X(Slingshot, "Weapon_Range_SlingShot")        \
  X(Bow, "Weapon_Range_Bow")                    \
  X(Hammer, "Item_Hammer")                      \
  X(ArrowFire, "Item_Arrow_Fire")               \
  X(ArrowIce, "Item_Arrow_Ice")                 \
  X(ArrowLight, "Item_Arrow_Light")             \
  X(Hookshot, "Item_Hookshot")                  \
  X(Din, "Item_DinFire")                        \
  X(Farore, "Item_FaroreWind")                  \
  X(Nayru, "Item_NayruLove")                    \
  X(OcarinaFairy, "Item_Ocarina_Fairy")         \
  X(OcarinaTime, "Item_Ocarina_Time")           \
  X(Bottle, "Item_Bottle")                      \
  X(SwordKokiri, "Weapon_Sword_Kokiri")         \
  X(SwordMaster, "Weapon_Sword_Master")         \
  X(SwordGiant, "Weapon_Sword_Giant")           \
  X(ShieldDeku, "Weapon_Shield_Deku")           \
  X(ShieldHylian, "Weapon_Shield_Hylian")       \
  X(ShieldMirror, "Weapon_Shield_Mirror")       \
  X(TunicGoron, "Armor_Adult_Goron")            \
  X(TunicZora, "Armor_Adult_Zora")              \
  X(BootsIron, "Armor_Adult_HeavyBoot")         \
  X(BootsHover, "Armor_Adult_HoverBoot")        \
  X(Lens, "Armor_GlassTruth")                   \
  X(Agony, "Item_AgonyStone")                   \
  X(GerudoCard, "Item_Token_Gerudo")            \
  X(Bracelet, "Armor_Child_Gauntlet_Goron")     \
  X(Gauntlets, "Armor_Adult_Gauntlet_Silver")   \
  X(Scale, "Item_Scale_Silver")                 \
  X(Skulltula, "Item_Token_Gold")               \
  X(Defense, "Item_FairyBless_DefenseDouble")   \
  X(Wallet, "Item_Wallet_Small")                \
  X(BombBag, "Item_BombBag_Small")              \
  X(Quiver, "Item_Quiver_Small")                \
  X(BulletBag, "Item_BulletBag_Small")          \
  X(StickBag, "Item_StickBag_Small")            \
  X(NutBag, "Item_NutBag_Small")                \
  X(Longshot, "Item_Longshot")                  \
  X(SwordBroken, "Weapon_Sword_BrokenGiant")    \
  X(SwordBiggoron, "Weapon_Sword_Biggoron")     \
  X(GauntletsGold, "Armor_Adult_Gauntlet_Gold") \
  X(ScaleGold, "Item_Scale_Gold")               \
  X(MagicDouble, "Item_FairyBless_MPDouble")    \
  X(PotionGreen, "Item_Bottle_GreenPotion")     \
  X(ScrubSeed, "Item_ScrubBusinessSeed")        \
  X(MaskKeaton, "Armor_Child_Mask_Keaton")      \
  X(MaskSkull, "Armor_Child_Mask_Skull")        \
  X(MaskSpooky, "Armor_Child_Mask_Spooky")      \
  X(MaskBunny, "Armor_Child_Mask_Bunny")        \
  X(MaskGoron, "Armor_Child_Mask_Goron")        \
  X(MaskZora, "Armor_Child_Mask_Zora")          \
  X(MaskGerudo, "Armor_Child_Mask_Gerudo")      \
  X(MaskTruth, "Armor_Child_Mask_Truth")        \
  X(MaskFairyKid, "Armor_Child_Mask_Amiibo0")   \
  X(MaskPrincess, "Armor_Child_Mask_Amiibo1")   \
  X(BottleRedPotion, "Item_Bottle_RedPotion")   \
  X(BottleBluePotion, "Item_Bottle_BluePotion") \
  X(BottleBlueFire, "Item_Bottle_BlueFire")     \
  X(BottleFish, "Item_Bottle_Fish")             \
  X(BottleLetter, "Item_Bottle_Letter")         \
  X(BottleBigPoe, "Item_Bottle_BigPoe")         \
  X(BottlePoe, "Item_Bottle_Poe")               \
  X(BottleBug, "Item_Bottle_Bug")               \
  X(BottleFairy, "Item_Bottle_Fairy")           \
  X(BottleMilk, "Item_Bottle_Milk")             \
  X(BottleHalfMilk, "Item_Bottle_HalfMilk")     \
  X(WeirdEgg, "Item_WeirdEgg")                  \
  X(Cucco, "Item_AlarmCucco")                   \
  X(ZeldaLetter, "Item_ZeldaLetter")            \
  X(PocketEgg, "Item_PocketEgg")                \
  X(PocketCucco, "Item_PocketCucco")            \
  X(Cojiro, "Item_CojiroCucco")                 \
  X(OddMushroom, "Item_OddMushroom")            \
  X(OddPotion, "Item_OddPowder")                \
  X(PoacherSaw, "Item_PoacherSaw")              \
  X(BrokenSword, "Item_BrokenSword")            \
  X(Prescription, "Item_Prescription")          \
  X(EyeballFrog, "Item_EyeballFrog")            \
  X(EyeDrops, "Item_EyeDrop")                   \
  X(ClaimCheck, "Item_ClaimCheck")

// Controller picture & item icon IDs (None = 0 for .bss zero-init).
enum class GamePic : i32 {
  None = 0,
#define GZ_PIC_ENUM(id, name) id,
  GZ_SHARED_PICS(GZ_PIC_ENUM)
  SharedCount,
  RupeeDummy_ = SharedCount - 1,
  GZ_ICON_PICS(GZ_PIC_ENUM)
#undef GZ_PIC_ENUM
  Count,
};

inline constexpr usize kGamePicCount = std::to_underlying(GamePic::Count);
// The pictures of the game's Common UI archive (Pro .. PlateRim), shared index = GamePic - 1.
inline constexpr usize kSharedPics = std::to_underlying(GamePic::SharedCount) - 1;
inline constexpr i32 kIconSizePx = 64;
inline constexpr i32 kIconAtlasCols = 10;
inline constexpr i32 kIconAtlasRows = 10;
inline constexpr i32 kIconAtlasSlots = kIconAtlasCols * kIconAtlasRows;
inline constexpr i32 kIconAtlasW = kIconAtlasCols * kIconSizePx;
inline constexpr i32 kIconAtlasH = kIconAtlasRows * kIconSizePx;

// Game thread, every frame once the GPU UI is up: loads some more (a few milliseconds' worth)
// until they're all there. The first start reads them from the game's files (the Common archive
// a block at a time, then each icon's file), later ones from the SD card (sloperinaGZ/cache, made
// by the first). What ran out of memory is tried again later; what can't be had is logged.
void game_image_frame() noexcept;

// Maps a GamePic to its [0..kIconAtlasSlots) atlas slot index (the heart: 0), or -1 if not an icon.
i32 game_image_icon_slot(GamePic pic) noexcept;

// Normalized alpha bounding box [x0, y0, x1, y1] of a loaded icon slot.
std::array<f32, 4> game_image_icon_box(GamePic pic) noexcept;

// Returns the 64x64 RGBA8 pixels of a loaded icon, or nullptr if not yet loaded.
const u8* game_image_icon_rgba(GamePic pic) noexcept;

// Monotonic counter incremented each time an icon slot is filled.
u32 game_image_atlas_version() noexcept;

// True once `pic` can't come: not in this version of the game, or it couldn't be read.
bool game_image_lost(GamePic pic) noexcept;

// A picture of the Common archive as the game packages it (BNTX), for an NVN texture: its place in
// the batch's memory, its NVN format and packaged layout, its channels' sources. size 0: not there.
struct SharedPicDesc {
  u64 offset = 0;
  u64 size = 0;
  i32 width = 0;
  i32 height = 0;
  i32 format = 0;
  std::array<u8, 8> layout{};
  std::array<u8, 4> swizzle{};
};

struct SharedPicBatch {
  u8* mem = nullptr;  // 4 KiB-aligned, a multiple of 4 KiB bytes, kept
  usize size = 0;
  std::array<SharedPicDesc, kSharedPics> pics{};  // by shared index (GamePic - 1)
  bool ready = false;
};

// The Common archive's pictures once loaded (safe to poll from the render thread), else nullptr.
const SharedPicBatch* game_image_shared_batch() noexcept;

}  // namespace gz::render
