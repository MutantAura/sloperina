#include "app/remote_debug.hpp"

#include <array>
#include <cmath>

#include "features/views/guardview.hpp"
#include "game/actors.hpp"
#include "game/env.hpp"
#include "game/link.hpp"
#include "game/offsets.hpp"
#include "game/phive.hpp"
#include "platform/memory.hpp"
#include "render/nvn_hook.hpp"

namespace gz::app::remote {

namespace {

constexpr usize kMaxNamed = 8;
constexpr i32 kMaxFound = 24;
constexpr u32 kCompScan = 0x800;
constexpr u32 kCompBytes = 0x2000;
constexpr u32 kInnerBytes = 0x200;
constexpr u32 kAttention = 0x578;
constexpr u32 kAttentionSlot = 0x1A70;
constexpr u32 kAttentionSender = 0x160;
constexpr u32 kActorId = 0x18;
constexpr u32 kBsaFlags = 0x24;
constexpr u32 kCompAs = 0x40;
constexpr u32 kAsSlotSize = 0x48;
constexpr u32 kHoldGuard = 0x10;
constexpr u32 kOwnerState = 0x70;

constinit std::array<uptr, kMaxNamed> g_named{};
constinit std::array<u8, kCompBytes> g_comp{};
constinit std::array<u8, kInnerBytes> g_inner{};

platform::IMemory* memory() noexcept {
  const auto& env = game::active_env();
  return env ? env.mem : nullptr;
}

template <typename T>
T rd(platform::IMemory& mem, uptr addr) noexcept {
  if (addr < 0x1000u)
    return T{};
  const auto r = mem.read<T>(addr);
  return r.has_value() ? *r : T{};
}

uptr rd_ptr(platform::IMemory& mem, uptr addr) noexcept {
  const uptr p = rd<uptr>(mem, addr);
  return (p & 7) ? 0 : p;
}

template <typename T>
T at(const u8* buf, usize off) noexcept {
  T v;
  __builtin_memcpy(&v, buf + off, sizeof(T));
  return v;
}

void hex(StringSink& out, u64 v) noexcept {
  out.append("0x");
  out.append_hex(v, 0, false);
}

std::optional<u64> parse_hex(std::string_view s) noexcept { return parse_u64(s, 16); }

bool run_actor(std::string_view args, StringSink& out) noexcept {
  const std::string_view name = next_token(args);
  const usize n = name.empty() ? 0 : game::actors_named(name, g_named);
  for (usize i = 0; i < n; ++i) {
    out.append("actor: ");
    out.append(name);
    out.push_back(' ');
    hex(out, g_named[i]);
    out.append(" instance ");
    out.append_int(game::actor_instance_id(g_named[i]).value_or(0));
    out.append(" rails ");
    out.append_int(features::guardview_feature().rails_of(g_named[i]));
    out.push_back('\n');
  }
  out.append(n ? "actor: " : "err: actor: ");
  out.append_int(n);
  out.append(" named ");
  out.append(name);
  out.push_back('\n');
  return n > 0;
}

bool run_attention(StringSink& out) noexcept {
  platform::IMemory* mem = memory();
  if (!mem) {
    out.append("err: attention: no game\n");
    return false;
  }
  const uptr link = game::link_actor();
  const uptr comps = link ? rd_ptr(*mem, link + game::off::kActorComponents) : 0;
  const uptr attention = comps ? rd_ptr(*mem, comps + kAttention) : 0;
  const uptr record = attention ? rd_ptr(*mem, attention + kAttentionSlot) : 0;
  const uptr target = record ? rd_ptr(*mem, record + 8) : 0;
  out.append("attention: link ");
  hex(out, link);
  out.append(" components ");
  hex(out, comps);
  out.append(" attention ");
  hex(out, attention);
  out.append(" slot ");
  hex(out, attention ? attention + kAttentionSlot : 0);
  out.append(" record ");
  hex(out, record);
  out.append(" target ");
  hex(out, target);
  out.append(" main ");
  hex(out, game::active_env().main_base);
  out.push_back('\n');
  return true;
}

// Each of Link's components ([[link+0x270]+k]) read 0x2000 bytes deep and one pointer further,
// for the value, and (for an actor's address) its components, its attention sender and its id.
bool run_findref(std::string_view args, StringSink& out) noexcept {
  platform::IMemory* mem = memory();
  const u64 value = parse_hex(next_token(args)).value_or(0);
  const uptr link = game::link_actor();
  const uptr components = (mem && link) ? rd_ptr(*mem, link + game::off::kActorComponents) : 0;
  if (!value || !components) {
    out.append("err: findref: a hex value, with Link there\n");
    return false;
  }
  std::array<u64, 4> values{value, 0, 0, 0};
  static constexpr std::array<std::string_view, 4> kWhat{"actor", "components", "sender", "id"};
  if (!(value & 7) && mem->is_mapped(value + game::off::kActorComponents, 8, platform::MemPerm::Read)) {
    values[1] = rd_ptr(*mem, value + game::off::kActorComponents);
    values[2] = values[1] ? rd_ptr(*mem, values[1] + kAttentionSender) : 0;
    values[3] = rd<u32>(*mem, value + kActorId);
  }
  i32 found = 0;
  auto report = [&](usize w, u32 k, u32 o, std::optional<u32> p) noexcept {
    out.append("findref: ");
    out.append(kWhat[w]);
    out.append(p ? " at [[comp+" : " at [comp+");
    hex(out, k);
    out.append("]+");
    hex(out, o);
    if (p) {
      out.append("]+");
      hex(out, *p);
    }
    out.push_back('\n');
    ++found;
  };
  for (u32 k = 0; k < kCompScan && found < kMaxFound; k += 8) {
    if (!mem->is_mapped(components + k, 8, platform::MemPerm::Read))
      break;
    const uptr c = rd_ptr(*mem, components + k);
    if (!c || !mem->read_bytes(c, g_comp).has_value())
      continue;
    for (u32 o = 0; o < kCompBytes && found < kMaxFound; o += 4) {
      for (usize w = 0; w < values.size(); ++w) {
        if (!values[w])
          continue;
        const bool hit = w == 3 ? at<u32>(g_comp.data(), o) == static_cast<u32>(values[w])
                                : !(o & 7) && o + 8 <= kCompBytes && at<u64>(g_comp.data(), o) == values[w];
        if (hit)
          report(w, k, o, std::nullopt);
      }
      if ((o & 7) || o + 8 > kCompBytes)
        continue;
      const u64 v = at<u64>(g_comp.data(), o);
      if (!v || (v & 7) || v < 0x1000u || !mem->read_bytes(v, g_inner).has_value())
        continue;
      for (u32 p = 0; p < kInnerBytes && found < kMaxFound; p += 8)
        for (usize w = 0; w < 3; ++w)
          if (values[w] && at<u64>(g_inner.data(), p) == values[w])
            report(w, k, o, p);
    }
  }
  out.append("findref: ");
  out.append_int(found);
  out.append(" found\n");
  return true;
}

bool run_peek(std::string_view args, StringSink& out) noexcept {
  platform::IMemory* mem = memory();
  const auto addr_opt = parse_hex(next_token(args));
  i64 size = 64;
  const std::string_view count = next_token(args);
  if (!count.empty())
    size = parse_i64(count).value_or(0);
  if (!addr_opt || size < 8 || size > 256) {
    out.append("err: peek: a hex address, then how many bytes (up to 256)\n");
    return false;
  }
  const uptr addr = *addr_opt & ~static_cast<u64>(7);
  std::array<u8, 256> buf{};
  if (!mem || !addr ||
      !mem->read_bytes(addr, std::span<u8>(buf.data(), static_cast<usize>(size))).has_value()) {
    out.append("err: peek: ");
    hex(out, addr);
    out.append(" isn't readable\n");
    return false;
  }
  out.append("peek ");
  hex(out, addr);
  out.push_back(' ');
  out.append_int(size);
  out.push_back('\n');
  for (i64 o = 0; o + 8 <= size; o += 16) {
    out.append("+");
    out.append_hex_padded(static_cast<u64>(o), 3, false);
    out.push_back(' ');
    out.append_hex_padded(at<u64>(buf.data(), static_cast<usize>(o)), 16, false);
    if (o + 16 <= size) {
      out.push_back(' ');
      out.append_hex_padded(at<u64>(buf.data(), static_cast<usize>(o + 8)), 16, false);
    }
    out.push_back('\n');
  }
  return true;
}

bool run_nohit(std::string_view args, StringSink& out) noexcept {
  platform::IMemory* mem = memory();
  const u64 owner = parse_hex(next_token(args)).value_or(0);
  const auto on = parse_i64(next_token(args));
  if (!mem || !owner || !on || *on < 0 || *on > 1 ||
      !mem->is_mapped(owner + kOwnerState, 8, platform::MemPerm::Read) ||
      !game::cct_force_no_hit(game::CctHandles{.body = owner}, *on != 0)) {
    out.append("err: nohit: a body owner (hex), then 0 or 1\n");
    return false;
  }
  out.append("nohit ");
  hex(out, owner);
  out.push_back(' ');
  out.append_int(*on);
  out.push_back('\n');
  return true;
}

// An actor's BSA flags (bit 5 guard), which of its animation slots hold a guard event, its facing
// and its life.
bool run_guardbits(std::string_view args, StringSink& out) noexcept {
  platform::IMemory* mem = memory();
  const std::string_view name = next_token(args);
  const usize n = (mem && !name.empty()) ? game::actors_named(name, g_named) : 0;
  for (usize i = 0; i < n; ++i) {
    const uptr actor = g_named[i];
    const uptr comps = rd_ptr(*mem, actor + game::off::kActorComponents);
    const uptr bsa = comps ? rd_ptr(*mem, comps + game::off::kCompActions) : 0;
    const u32 flags = bsa ? rd<u32>(*mem, bsa + kBsaFlags) : 0;
    const f32 rot2 = rd<f32>(*mem, actor + game::off::kActorRot + 2 * 4);
    const f32 rot8 = rd<f32>(*mem, actor + game::off::kActorRot + 8 * 4);
    f32 yaw = std::atan2(rot2, rot8) * 57.29578f;
    if (yaw < 0)
      yaw += 360.0f;
    const uptr as = comps ? rd_ptr(*mem, comps + kCompAs) : 0;
    const uptr a1 = as ? rd_ptr(*mem, as + 0x18) : 0;
    const uptr ctl = a1 ? rd_ptr(*mem, a1 + 0x18) : 0;
    const u32 n_slots = ctl ? rd<u32>(*mem, ctl + 0x18) : 0;
    const uptr slots = ctl ? rd_ptr(*mem, ctl + 0x20) : 0;
    u32 holds = 0;
    for (u32 k = 0; slots && k < n_slots && k < 8; ++k) {
      const uptr e = rd_ptr(*mem, slots + k * kAsSlotSize);
      const uptr h = e ? rd_ptr(*mem, e + 0x58) : 0;
      if (h && (rd<u32>(*mem, h + 0x40) & kHoldGuard))
        holds |= 1u << k;
    }
    game::ActorInfo a{};
    const bool got = game::actor_read(actor, a);
    out.append("guardbits ");
    hex(out, actor);
    out.append(": bsa ");
    hex(out, bsa);
    out.append(" flags ");
    hex(out, flags);
    out.append(" guard ");
    out.append_int((flags >> 5) & 1);
    out.append(", as slots ");
    out.append_int(n_slots);
    out.append(" guard holds ");
    hex(out, holds);
    out.append(", facing ");
    out.append_fixed(yaw, 1);
    out.append(", life ");
    out.append_int(got && a.has_life ? a.hp : -1);
    out.append(" at ");
    out.append_fixed(got ? a.pos.x : 0.0f, 2);
    out.push_back(' ');
    out.append_fixed(got ? a.pos.z : 0.0f, 2);
    out.push_back('\n');
  }
  out.append("guardbits: ");
  out.append_int(n);
  out.push_back('\n');
  return true;
}

// hudtest <hex target> <hex cmd, 0 for any> <nth bind> | off
bool run_hudtest(std::string_view args, StringSink& out) noexcept {
  const std::string_view what = next_token(args);
  uptr target = 0, cmd = 0;
  i64 bind = 0;
  if (!iequals(what, "off")) {
    const auto t = parse_hex(what);
    const std::string_view cmd_word = next_token(args);
    const auto c = cmd_word.empty() ? std::optional<u64>(0) : parse_hex(cmd_word);
    const std::string_view bind_word = next_token(args);
    const auto k = bind_word.empty() ? std::optional<i64>(0) : parse_i64(bind_word);
    if (!t || !c || !k || *k < 0) {
      out.append("err: hudtest: a hex target, a hex command buffer (0 for any) and the nth bind; or off\n");
      return false;
    }
    target = *t;
    cmd = *c;
    bind = *k;
  }
  render::nvn_set_hud_test(target, cmd, static_cast<int>(bind));
  out.append("hudtest ");
  hex(out, target);
  out.push_back(' ');
  hex(out, cmd);
  out.push_back(' ');
  out.append_int(bind);
  out.push_back('\n');
  return true;
}

bool run_rtbinds(StringSink& out) noexcept {
  std::array<uptr, 16> cmds{};
  std::array<int, 16> runs{};
  const usize n = render::nvn_hud_binds(cmds, runs);
  for (usize i = 0; i < n; ++i) {
    out.append("rtbinds: cmd ");
    hex(out, cmds[i]);
    out.append(": ");
    out.append_int(runs[i]);
    out.append(" binds\n");
  }
  out.append("rtbinds: ");
  out.append_int(n);
  out.append(" command buffers\n");
  render::nvn_hud_bind_log(out);
  return true;
}

}  // namespace

std::optional<bool> run_debug_command(std::string_view verb, std::string_view args,
                                      StringSink& out) noexcept {
  if (iequals(verb, "actor"))
    return run_actor(args, out);
  if (iequals(verb, "attention"))
    return run_attention(out);
  if (iequals(verb, "findref"))
    return run_findref(args, out);
  if (iequals(verb, "peek"))
    return run_peek(args, out);
  if (iequals(verb, "nohit"))
    return run_nohit(args, out);
  if (iequals(verb, "guardbits"))
    return run_guardbits(args, out);
  if (iequals(verb, "hudtest"))
    return run_hudtest(args, out);
  if (iequals(verb, "rtbinds"))
    return run_rtbinds(out);
  return std::nullopt;
}

}  // namespace gz::app::remote
