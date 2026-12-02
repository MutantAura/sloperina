#include "cheats.h"

#include "gamedata.h"
#include "link.h"
#include "sys.h"
#include "z64hd.h"

const char *const cheat_names[CHEAT_COUNT] = {
  "energy", "rupees", "magic", "deku sticks", "deku nuts", "deku seeds", "bombs", "arrows",
  "bombchus", "magic beans", "2x movement speed", "walk through walls", "business scrub seeds",
  "mute bgm", "hover timer",
};
bool cheats[CHEAT_COUNT];

/* Int field hashes (field_hashes.json titles) */
#define HASH_RUPEES          0xA77921D7u
#define HASH_WALLET_CAPACITY 0xE0010A50u
#define HASH_MAGIC           0x76B18200u /* Current magic */
#define HASH_MAGIC_CAPACITY  0x12D63A97u /* Magic capacity */
/* the business scrub seed: PouchData.Item_ScrubBusinessSeed.StockNum, IsGet.Item_ScrubBusinessSeed, and its most
 * (FixedMaxNum in its PouchContentParam, Pack/Actor/Pouch_ScrubBusinessSeed.pack; the beans' is the 10 below) */
#define HASH_SCRUB_SEEDS     0x600E29EBu
#define HASH_SCRUB_SEED_GOT  0xCFBB16F6u
#define SCRUB_SEEDS_MAX      30

/* The ammo cheats, CHEAT_STICKS..CHEAT_BEANS: each count is filled to its capacity field, or to a
 * fixed maximum for those without one. */
static const struct {
  uint32_t count_hash;
  uint32_t capacity_hash; /* 0: use fixed_max */
  int32_t fixed_max;
} ammo_fields[] = {
  [CHEAT_STICKS - CHEAT_STICKS]   = { 0xB9494411, 0x457616B0, 0 },
  [CHEAT_NUTS - CHEAT_STICKS]     = { 0xF30D9F54, 0x735B00F7, 0 },
  [CHEAT_SEEDS - CHEAT_STICKS]    = { 0x5FADF7FC, 0xAE8CC742, 0 },
  [CHEAT_BOMBS - CHEAT_STICKS]    = { 0xDB1BCD4F, 0xE753508B, 0 },
  [CHEAT_ARROWS - CHEAT_STICKS]   = { 0x518EC74B, 0x418DB791, 0 },
  [CHEAT_BOMBCHUS - CHEAT_STICKS] = { 0xDF7C517A, 0, 50 },
  [CHEAT_BEANS - CHEAT_STICKS]    = { 0xB003124D, 0, 10 },
};

/* Set an Int field to `target` unless it's already there (SetInt is queued, so skip needless ones). */
static void fill_to(uint32_t field_hash, int32_t target)
{
  int32_t value;
  if (gd_get_int(field_hash, &value) && value != target)
    gd_set_int(field_hash, target);
}

/* The magic meter object lives inline inside Link's player component at +0x1B78: it writes
 * clamp(value, 0, capacity) into the save field every frame (FINDINGS §1 "Magic"). It holds the
 * two field hashes at +0x38/+0x3C and the value at +0x44. */
#define ACTOR_COMPONENTS     0x270
#define COMPONENTS_PLAYER    0x358
#define PLAYER_ACTOR         0x18
#define PLAYER_FLAGS         0x2C
#define PLAYER_FLAG_HOVERING 0x40   /* bit 6: currently hovering with Hover Boots */
#define PLAYER_HOVER_TIME    0x15F8 /* float: remaining hover duration */
#define PLAYER_HOVER_INITIAL 0x15FC /* float: initial hover duration set at hover start */
#define PLAYER_HOVER_SIZE    0x1600 /* what must be mapped from the player component's start */
#define PLAYER_MAGIC_OBJ     0x1B78
#define MAGIC_OBJ_HASHES     0x38 /* u32 magic hash, then u32 capacity hash */
#define MAGIC_OBJ_VALUE      0x44 /* s32 current magic */
#define MAGIC_OBJ_SIZE       0x48 /* what must be mapped from the object's start */

/* Link's player component, resolved directly from his actor, or 0. */
static uintptr_t link_player(void)
{
  uintptr_t actor = link_actor();
  uintptr_t components = actor ? sys_ptr(actor + ACTOR_COMPONENTS) : 0;
  uintptr_t player = components ? sys_ptr(components + COMPONENTS_PLAYER) : 0;
  if (!player || (player & 7) || sys_ptr(player + PLAYER_ACTOR) != actor)
    return 0;
  return player;
}

/* The meter's current magic, resolved directly from Link's player component, or 0. */
static int32_t *magic_value(void)
{
  const uint64_t hashes = (uint64_t)HASH_MAGIC_CAPACITY << 32 | HASH_MAGIC;
  uintptr_t player = link_player();
  if (!player || player > UINTPTR_MAX - (PLAYER_MAGIC_OBJ + MAGIC_OBJ_SIZE))
    return 0;
  uintptr_t obj = player + PLAYER_MAGIC_OBJ;
  if (!sys_mapped(obj, MAGIC_OBJ_SIZE, SYS_PERM_R | SYS_PERM_W) ||
      *(const volatile uint64_t *)(obj + MAGIC_OBJ_HASHES) != hashes)
    return 0;
  return (int32_t *)(obj + MAGIC_OBJ_VALUE);
}

/* Hover boots timer lives inline on Link's player component (identical in 1.0.0 and 1.1.1):
 * while bit 6 of +0x2C is set, the game ticks +0x15F8 down toward 0 and ends hover at <= FLT_EPSILON.
 * Refilling it to the initial duration at +0x15FC keeps hover active without affecting landing,
 * unequipping, ledge grabs, or damage. */
static void hover_timer_frame(void)
{
  if (!cheats[CHEAT_HOVER_TIMER])
    return;
  uintptr_t player = link_player();
  if (!player || player > UINTPTR_MAX - PLAYER_HOVER_SIZE ||
      !sys_mapped(player, PLAYER_HOVER_SIZE, SYS_PERM_R | SYS_PERM_W))
    return;
  if (!(*(const volatile uint8_t *)(player + PLAYER_FLAGS) & PLAYER_FLAG_HOVERING))
    return;
  float initial = *(const volatile float *)(player + PLAYER_HOVER_INITIAL);
  volatile float *remaining = (volatile float *)(player + PLAYER_HOVER_TIME);
  if (initial > 0.0f && *remaining < initial)
    *remaining = initial;
}

void magic_set(int32_t value)
{
  int32_t *meter_value = magic_value();
  if (meter_value)
    *meter_value = value;
  gd_set_int(HASH_MAGIC, value);
}

/* aal::GroupMgr layout (identical in 1.0.0 and 1.1.1): [aal::System + 0x18], ready byte at +0x08,
 * sorted {u32 crc32, u32 pad, Group*} table at +0x840 (count) / +0x848 (entries). Group::setMute(bool, float)
 * is virtual slot +0x68 (GroupFolder recurses to children; SoundGroup drives its mMuteFader at +0x78). */
#define AAL_SYS_GROUP_MGR       0x18
#define GROUP_MGR_READY         0x08
#define GROUP_MGR_TABLE_COUNT   0x840
#define GROUP_MGR_TABLE_ENTRIES 0x848
#define GROUP_MGR_SIZE          0x850
#define GROUP_VT_SET_MUTE       0x68
#define BGM_MUTE_FADE_SEC       0.05f

/* IEEE CRC-32 of the BGM sound groups (Fanfare / SFX / OcarinaPlaying are intentionally excluded). */
static const uint32_t bgm_group_crcs[] = {
  0x95E06039u, /* Bgm (BgmDefault, BgmEndReverb, BgmEnemyBattle) */
  0xA65EA6E1u, /* BgmInsideWorldFolder (BgmInsideWorld, BgmActorPlaying) */
  0xB78F0FDFu, /* DemoBgmDefault (cutscene BGM, without DemoActor/DemoVoice) */
};

static uintptr_t bgm_group_find(uintptr_t group_mgr, uint32_t crc)
{
  uint32_t count = 0;
  if (!sys_read32(group_mgr + GROUP_MGR_TABLE_COUNT, &count) || count == 0 || count > 512)
    return 0;
  uintptr_t entries = sys_ptr(group_mgr + GROUP_MGR_TABLE_ENTRIES);
  if (!entries || (entries & 7) || !sys_mapped(entries, (size_t)count * 16, SYS_PERM_R))
    return 0;
  uint32_t lo = 0, hi = count;
  while (lo < hi) {
    uint32_t mid = lo + (hi - lo) / 2;
    uintptr_t e = entries + (uintptr_t)mid * 16;
    uint32_t h = *(const uint32_t *)e;
    if (h == crc)
      return sys_ptr(e + 8);
    if (h < crc)
      lo = mid + 1;
    else
      hi = mid;
  }
  return 0;
}

static bool bgm_mute_apply(bool mute)
{
  if (!z64hd_game || !z64hd_game->aal_system_ptr)
    return false;
  uintptr_t aal_sys = sys_ptr(MAIN(z64hd_game->aal_system_ptr));
  uintptr_t group_mgr = aal_sys ? sys_ptr(aal_sys + AAL_SYS_GROUP_MGR) : 0;
  if (!group_mgr || (group_mgr & 7) || !sys_mapped(group_mgr, GROUP_MGR_SIZE, SYS_PERM_R) ||
      *(const uint8_t *)(group_mgr + GROUP_MGR_READY) != 1)
    return false;
  bool any = false;
  for (size_t i = 0; i < sizeof(bgm_group_crcs) / sizeof(bgm_group_crcs[0]); i++) {
    uintptr_t grp = bgm_group_find(group_mgr, bgm_group_crcs[i]);
    uintptr_t vt = grp ? sys_ptr(grp) : 0;
    uintptr_t fn = vt ? sys_ptr(vt + GROUP_VT_SET_MUTE) : 0;
    if (!fn || !sys_mapped(fn, 4, SYS_PERM_R | SYS_PERM_X))
      continue;
    ((void (*)(uintptr_t, bool, float))fn)(grp, mute, BGM_MUTE_FADE_SEC);
    any = true;
  }
  return any;
}

static void bgm_mute_frame(void)
{
  static int8_t applied = -1;
  int8_t want = cheats[CHEAT_MUTE_BGM] ? 1 : 0;
  if (want == applied)
    return;
  if (applied < 0 && !want) {
    applied = 0; /* default state at boot: don't touch audio groups until muted */
    return;
  }
  if (bgm_mute_apply(want != 0))
    applied = want;
}

void cheats_frame(void)
{
  bgm_mute_frame();
  hover_timer_frame();
  if (!gd_ready())
    return;
  if (cheats[CHEAT_ENERGY]) {
    int32_t *current, *max;
    if (link_health(&current, &max) && *current < *max)
      *current = *max;
  }
  if (cheats[CHEAT_RUPEES]) {
    int32_t wallet;
    if (gd_get_int(HASH_WALLET_CAPACITY, &wallet))
      fill_to(HASH_RUPEES, wallet);
  }
  if (cheats[CHEAT_MAGIC]) {
    int32_t capacity, current;
    if (gd_get_int(HASH_MAGIC_CAPACITY, &capacity) && capacity > 0 && gd_get_int(HASH_MAGIC, &current) &&
        current != capacity) {
      magic_set(capacity);
    }
  }
  for (int cheat = CHEAT_STICKS; cheat <= CHEAT_BEANS; cheat++) {
    if (!cheats[cheat])
      continue;
    int32_t target = ammo_fields[cheat - CHEAT_STICKS].fixed_max;
    uint32_t capacity_hash = ammo_fields[cheat - CHEAT_STICKS].capacity_hash;
    if (capacity_hash && !gd_get_int(capacity_hash, &target))
      continue;
    fill_to(ammo_fields[cheat - CHEAT_STICKS].count_hash, target);
  }
  if (cheats[CHEAT_SCRUB_SEEDS]) { /* got as well: without it the item screen shows the slot empty */
    bool got;
    fill_to(HASH_SCRUB_SEEDS, SCRUB_SEEDS_MAX);
    if (gd_get_bool(HASH_SCRUB_SEED_GOT, &got) && !got)
      gd_set_bool(HASH_SCRUB_SEED_GOT, true);
  }
}
