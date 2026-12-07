#include "game/pause_mgr.hpp"

#include "core/hash.hpp"
#include "game/env.hpp"

namespace gz::game {

namespace {

constexpr usize kNumPauseTypes = 20;
constexpr u32 kTypeSize = 0x20;
constexpr u32 kTypeIdOff = 0x08;
constexpr u32 kTypeMasksOff = 0x0C;
constexpr u32 kTypeCountOff = 0x1C;
constexpr u32 kCountFlag = 0x80000000u;
constexpr u32 kMgrMasksOff = 0x30;
constexpr u32 kFreezeViewBit = 0x2u;

constinit bool g_frozen = false;
constinit std::array<u32, 3> g_saved_freeze_masks{};

struct PauseTable {
  platform::GamePtr<void> mgr;
  platform::GamePtr<void> entries;
};

std::optional<PauseTable> locate_table() noexcept {
  const auto& env = active_env();
  if (!env)
    return std::nullopt;
  auto mgr_addr = env.main_ptr<uptr>(env.build->pause_mgr_ptr).read();
  if (!mgr_addr.has_value() || *mgr_addr == 0 || (*mgr_addr & 7u) != 0)
    return std::nullopt;

  auto mgr = env.ptr<void>(*mgr_addr);
  auto count = mgr.read_at<u64>(0);
  if (!count.has_value() || *count != kNumPauseTypes)
    return std::nullopt;

  auto table_addr = mgr.read_at<uptr>(8);
  if (!table_addr.has_value() || *table_addr == 0 || (*table_addr & 7u) != 0)
    return std::nullopt;

  if (!env.mem->is_mapped(*table_addr, kNumPauseTypes * kTypeSize, platform::MemPerm::ReadWrite) ||
      !env.mem->is_mapped(*mgr_addr + kMgrMasksOff, 12, platform::MemPerm::ReadWrite)) {
    return std::nullopt;
  }

  auto entries = env.ptr<void>(*table_addr);
  bool saw_game = false;
  u32 prev_id = 0;
  for (usize i = 0; i < kNumPauseTypes; ++i) {
    auto id = entries.read_at<u32>(static_cast<u32>(i) * kTypeSize + kTypeIdOff);
    if (!id.has_value())
      return std::nullopt;
    if (i > 0 && *id <= prev_id)
      return std::nullopt;
    prev_id = *id;
    if (*id == kPauseGame)
      saw_game = true;
  }
  if (!saw_game)
    return std::nullopt;

  return PauseTable{mgr, entries};
}

void recompute_masks(const PauseTable& pt) noexcept {
  std::array<u32, 3> combined{0, 0, 0};
  for (usize i = 0; i < kNumPauseTypes; ++i) {
    const u32 base = static_cast<u32>(i) * kTypeSize;
    auto cnt = pt.entries.read_at<u32>(base + kTypeCountOff);
    if (!cnt.has_value() || (*cnt & ~kCountFlag) == 0)
      continue;
    for (u32 k = 0; k < 3; ++k) {
      if (auto m = pt.entries.read_at<u32>(base + kTypeMasksOff + k * 4u); m.has_value())
        combined[k] |= *m;
    }
  }
  for (u32 k = 0; k < 3; ++k)
    (void)pt.mgr.at_offset<u32>(kMgrMasksOff + k * 4u).write(combined[k]);
}

std::optional<u32> find_entry_offset(const PauseTable& pt, u32 id) noexcept {
  for (usize i = 0; i < kNumPauseTypes; ++i) {
    const u32 base = static_cast<u32>(i) * kTypeSize;
    auto cur = pt.entries.read_at<u32>(base + kTypeIdOff);
    if (cur.has_value() && *cur == id)
      return base;
  }
  return std::nullopt;
}

}  // namespace

u32 pause_id(std::string_view s) noexcept {
  if (s.empty())
    return 0;
  if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
    auto parsed = parse_u64(s, 16);
    if (!parsed.has_value() || *parsed > 0xFFFFFFFFull)
      return 0;
    return static_cast<u32>(*parsed);
  }
  return murmur3(s);
}

std::optional<i32> pause_count(u32 id) noexcept {
  auto pt = locate_table();
  if (!pt.has_value())
    return std::nullopt;
  auto off = find_entry_offset(*pt, id);
  if (!off.has_value())
    return std::nullopt;
  auto raw = pt->entries.read_at<u32>(*off + kTypeCountOff);
  if (!raw.has_value())
    return std::nullopt;
  return static_cast<i32>(*raw & ~kCountFlag);
}

bool pause_add(u32 id, i32 delta) noexcept {
  auto pt = locate_table();
  if (!pt.has_value())
    return false;
  auto off = find_entry_offset(*pt, id);
  if (!off.has_value())
    return false;
  auto p = pt->entries.at_offset<u32>(*off + kTypeCountOff);
  auto cur = p.read();
  if (!cur.has_value())
    return false;
  const i32 next_val = static_cast<i32>(*cur & ~kCountFlag) + delta;
  const u32 encoded = (*cur & kCountFlag) | static_cast<u32>(next_val < 0 ? 0 : next_val);
  if (!p.write(encoded).has_value())
    return false;
  recompute_masks(*pt);
  return true;
}

bool pause_set_masks(u32 id, std::array<u32, 3> masks, std::array<u32, 3>* prev_out) noexcept {
  auto pt = locate_table();
  if (!pt.has_value())
    return false;
  auto off = find_entry_offset(*pt, id);
  if (!off.has_value())
    return false;
  for (u32 k = 0; k < 3; ++k) {
    auto mp = pt->entries.at_offset<u32>(*off + kTypeMasksOff + k * 4u);
    if (prev_out) {
      auto old = mp.read();
      if (!old.has_value())
        return false;
      (*prev_out)[k] = *old;
    }
    if (!mp.write(masks[k]).has_value())
      return false;
  }
  recompute_masks(*pt);
  return true;
}

bool pause_freeze(bool on) noexcept {
  if (on == g_frozen)
    return true;
  auto pt = locate_table();
  if (!pt.has_value())
    return false;
  auto off = find_entry_offset(*pt, kPauseDebug);
  if (!off.has_value())
    return false;
  if (on) {
    std::array<u32, 3> own{};
    for (u32 k = 0; k < 3; ++k) {
      auto m = pt->entries.read_at<u32>(*off + kTypeMasksOff + k * 4u);
      if (!m.has_value())
        return false;
      own[k] = *m;
    }
    g_saved_freeze_masks = own;
    const std::array<u32, 3> with{own[0], own[1], own[2] | kFreezeViewBit};
    if (!pause_set_masks(kPauseDebug, with, nullptr))
      return false;
    if (!pause_add(kPauseDebug, 1))
      return false;
  } else {
    (void)pause_add(kPauseDebug, -1);
    (void)pause_set_masks(kPauseDebug, g_saved_freeze_masks, nullptr);
  }
  g_frozen = on;
  return true;
}

void pause_list(StringSink& out) noexcept {
  auto pt = locate_table();
  if (!pt.has_value()) {
    out.append("the pause manager isn't where this build's offset says\n");
    return;
  }
  const auto& env = active_env();
  for (usize i = 0; i < kNumPauseTypes; ++i) {
    const u32 base = static_cast<u32>(i) * kTypeSize;
    FixedString<48> name("?");
    if (auto name_addr = pt->entries.read_at<uptr>(base);
        name_addr.has_value() && *name_addr >= 0x1000u) {
      FixedString<48> tmp;
      for (usize k = 0; k < 47; ++k) {
        auto ch = env.ptr<char>(*name_addr + k).read();
        if (!ch.has_value() || *ch == '\0')
          break;
        tmp.push_back(*ch);
      }
      if (!tmp.empty())
        name = tmp;
    }
    const u32 id = pt->entries.read_at<u32>(base + kTypeIdOff).value_or(0u);
    const u32 m0 = pt->entries.read_at<u32>(base + kTypeMasksOff).value_or(0u);
    const u32 m1 = pt->entries.read_at<u32>(base + kTypeMasksOff + 4u).value_or(0u);
    const u32 m2 = pt->entries.read_at<u32>(base + kTypeMasksOff + 8u).value_or(0u);
    const u32 cnt = pt->entries.read_at<u32>(base + kTypeCountOff).value_or(0u) & ~kCountFlag;

    out.append(name.view());
    out.append(" 0x");
    out.append_hex(id);
    out.append(" masks ");
    out.append_hex(m0, 8);
    out.push_back(' ');
    out.append_hex(m1, 8);
    out.push_back(' ');
    out.append_hex(m2, 8);
    out.append(" count ");
    out.append_int(cnt);
    out.push_back('\n');
  }
}

}  // namespace gz::game
