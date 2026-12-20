#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <limits>
#include <ranges>
#include <span>
#include <utility>
#include <variant>

#include "core/alloc.hpp"
#include "core/binary.hpp"
#include "core/containers.hpp"
#include "core/hash.hpp"
#include "core/math.hpp"
#include "core/string.hpp"
#include "core/triple_buffer.hpp"
#include "game/builds.hpp"

using namespace gz;

static void test_murmur3() {
  assert(murmur3("SimpleIntForMessage3") == 0xE670579Au);
  assert(murmur3("Sequence_CurrentBanc") == 0x1D6189DAu);
  assert(murmur3("Sequence_IsLoadingBanc") == 0xEF2B60C2u);
  assert(murmur3("Sequence_IsChildhood") == 0xCEA220D3u);
  assert(murmur3("PlayerStatus.MP") == 0x76B18200u);
}

static void test_fixed_string_and_parse() {
  FixedString<8> s("hello");
  assert(s == "hello");
  assert(s.size() == 5);
  assert(s.append(" world") == 2);
  assert(s == "hello w");
  assert(!s.push_back('!'));

  assert(iequals("OotGZ", "ootgz"));
  assert(!iequals("OotGZ", "oot"));
  assert(trim_ascii("  \tabc \r\n") == "abc");

  assert(parse_u64("42") == 42u);
  assert(parse_u64("0x1A2b", 0) == 0x1A2Bu);
  assert(!parse_u64("xyz"));
  assert(parse_i64("-123") == -123);
  assert(parse_i64("+99") == 99);
  assert(!parse_i64(""));

  FixedString<32> fmt;
  fmt.cat(Fixed{-12.346, 2});
  assert(fmt == "-12.35");
  fmt.clear();
  fmt.cat(Fixed{-0.0001, 2});
  assert(fmt == "-0.00");
  fmt.clear();
  // Fixed is printf's "%.*f", digit for digit: ties to even on the exact binary value, the sign of
  // anything negative, every digit of large values, inf and nan.
  {
    const auto same = [](f64 v, int d) {
      FixedString<512> ours;
      ours.cat(Fixed{v, d});
      std::array<char, 512> want{};
      std::snprintf(want.data(), want.size(), "%.*f", d, v);
      if (ours.view() != std::string_view(want.data())) {
        std::printf("Fixed{%a, %d}: %s, printf %s\n", v, d, ours.c_str(), want.data());
        assert(false);
      }
    };
    const f64 kCases[] = {0.0,     -0.0,    0.5,     1.5,     2.5,      -2.5,    0.125,
                          0.375,   2.675,   1.005,   -0.004,  -0.0004,  0.0005,  -0.4,
                          123.456, 9.9995,  99.5,    999999.5, 1e15,    -1e15,   1.5e15,
                          3e16,    1e20,    -2.5e22, 3.4028234663852886e38, 1.7976931348623157e308,
                          5e-324,  -5e-324, 2.2250738585072014e-308, 0.1,  1.0 / 3,  -2.0 / 3,
                          4294967295.5, 18446744073709551616.0, 0.05, 0.15, 0.25, 0.35};
    for (const f64 v : kCases)
      for (int d = 0; d <= 9; ++d)
        same(v, d);
    u64 x = 0x9E3779B97F4A7C15ull;
    for (int i = 0; i < 20000; ++i) {  // random values of every size, and halves at 0..3 places
      x ^= x << 13;
      x ^= x >> 7;
      x ^= x << 17;
      const f64 v = std::bit_cast<f64>(x);
      if (v == v)
        same(v, static_cast<int>(x % 7));
      const f64 h = (static_cast<f64>(static_cast<i64>(x % 2000001) - 1000000) + 0.5) /
                    static_cast<f64>(1u << (x >> 40 & 3));
      same(h, static_cast<int>(x >> 50 & 3));
      same(static_cast<f64>(static_cast<f32>(h)), 3);
    }
    same(std::numeric_limits<f64>::infinity(), 2);
    same(-std::numeric_limits<f64>::infinity(), 0);
    same(std::numeric_limits<f64>::quiet_NaN(), 3);
    same(-std::numeric_limits<f64>::quiet_NaN(), 3);
  }
  fmt.cat(Pad{7, 3, '0'});
  assert(fmt == "007");
  fmt.clear();
  fmt.cat(Hex{0xABu, 4, false});
  assert(fmt == "00ab");

  std::array<char, 6> arr{};
  copy_to_array(arr, "abcdefg");
  assert(cstr_view(arr.data(), arr.size()) == "abcde");
}

// Integers through StringSink are printf's, digit for digit, and a full buffer keeps printf's prefix.
static void test_sink_numbers() {
  const auto same = [](std::string_view ours, const char* fmt, auto... args) {
    std::array<char, 128> want{};
    std::snprintf(want.data(), want.size(), fmt, args...);
    if (ours != std::string_view(want.data())) {
      std::printf("%s: %.*s, printf %s\n", fmt, static_cast<int>(ours.size()), ours.data(), want.data());
      assert(false);
    }
  };
  const i64 kValues[] = {0, 1, -1, 7, -7, 9, 10, -10, 99, 100, 255, -128, 127, 32767, -32768, 65535,
                         123456789, -123456789, 2147483647, -2147483647 - 1, 4294967295ll,
                         std::numeric_limits<i64>::max(), std::numeric_limits<i64>::min()};
  for (const i64 v : kValues) {
    for (int w = 0; w <= 22; w += (w < 6 ? 1 : 8)) {
      FixedString<128> s;
      const auto fresh = [&]() -> FixedString<128>& {
        s.clear();
        return s;
      };
      const usize width = static_cast<usize>(w);
      fresh().cat(v);
      same(s, "%lld", static_cast<long long>(v));
      fresh().cat(static_cast<u64>(v));
      same(s, "%llu", static_cast<unsigned long long>(v));
      fresh().cat(static_cast<i32>(v));
      same(s, "%d", static_cast<int>(v));
      fresh().cat(static_cast<u32>(v));
      same(s, "%u", static_cast<unsigned>(v));
      fresh().cat(static_cast<i16>(v), ' ', static_cast<u16>(v), ' ', static_cast<i8>(v), ' ', static_cast<u8>(v));
      same(s, "%d %u %d %u", static_cast<i16>(v), static_cast<u16>(v), static_cast<i8>(v), static_cast<u8>(v));
      fresh().cat(Pad{v, width});
      same(s, "%*lld", w, static_cast<long long>(v));
      fresh().cat(Pad{v, width, '0'});
      same(s, "%0*lld", w, static_cast<long long>(v));
      fresh().cat(Pad{static_cast<i32>(v), width}, '|', Pad{static_cast<u32>(v), width, '0'});
      same(s, "%*d|%0*u", w, static_cast<int>(v), w, static_cast<unsigned>(v));
      fresh().cat(Hex{static_cast<u64>(v), width});
      same(s, "%0*llX", w, static_cast<unsigned long long>(v));
      fresh().cat(Hex{static_cast<u32>(v), width, false}, ' ', Hex{static_cast<u8>(v)});
      same(s, "%0*x %X", w, static_cast<unsigned>(v), static_cast<unsigned>(static_cast<u8>(v)));
      fresh().sink().append_int(static_cast<u32>(v), 2);
      FixedString<128> bits;
      for (int b = 31; b >= 0; --b)
        if (!bits.empty() || b == 0 || (static_cast<u32>(v) >> b & 1u))
          bits.push_back((static_cast<u32>(v) >> b & 1u) ? '1' : '0');
      assert(s == bits.view());
      // a buffer of every size up to the whole text holds its start, and cat says how much it took
      FixedString<128> whole;
      whole.cat("v=", Pad{v, width, '0'}, " x=", Hex{static_cast<u64>(v), width}, " end");
      for (usize cap = 0; cap <= whole.size() + 2; ++cap) {
        std::array<char, 130> small{};
        small.fill('#');
        StringSink sink(std::span<char>(small.data(), cap));
        const usize n = sink.cat("v=", Pad{v, width, '0'}, " x=", Hex{static_cast<u64>(v), width}, " end");
        const usize fits = cap == 0 ? 0 : std::min(cap - 1, whole.size());
        assert(n == fits && sink.size() == fits);
        assert(sink.view() == sv_slice(whole.view(), 0, fits));
        assert(cap == 0 || small[fits] == '\0');
        assert(small[cap] == '#');
      }
    }
  }
  {
    FixedString<16> z;
    z.sink().append_int(35u, 36);
    z.sink().append_int(-71, 36);
    assert(z == "z-1z");
  }
  // the same at compile time
  constexpr auto text = [] {
    FixedString<48> s;
    s.cat("a", -42, ' ', Hex{0xBEEFu, 6}, ' ', Pad{-7, 4, '0'}, 'z');
    return s;
  }();
  static_assert(text.view() == "a-42 00BEEF -007z");
}

// FixedVec: what a full one does, removal in order, and that it is a plain contiguous range.
static void test_fixed_vec() {
  struct P {
    int a = 0;
    int b = 0;
    constexpr bool operator==(const P&) const noexcept = default;
  };
  using V = FixedVec<P, 4>;
  static_assert(std::is_trivially_destructible_v<V> && std::is_trivially_copyable_v<V>);
  static_assert(std::ranges::contiguous_range<V> && std::ranges::sized_range<V>);
  static_assert(std::convertible_to<V&, std::span<P>> && std::convertible_to<const V&, std::span<const P>>);
  static_assert(!std::convertible_to<const V&, std::span<P>>);
  // an empty one is all zero bytes, so a constinit global of it stays in .bss
  {
    constexpr V kEmpty{};
    std::array<u8, sizeof(V)> zero{};
    assert(std::memcmp(&kEmpty, zero.data(), sizeof(V)) == 0);
  }

  V v;
  assert(v.empty() && !v.full() && v.capacity() == 4 && v.begin() == v.end());
  assert((v.push_back({1, 10}) && v.emplace_back(2, 20) != nullptr && v.push_back(P{3, 30})));
  P* last = v.emplace_back(4, 40);
  assert(last == &v.back() && v.full() && v.size() == 4);
  // full: nothing is added and nothing changes
  assert((!v.push_back({5, 50}) && v.emplace_back(5, 50) == nullptr));
  assert((v.size() == 4 && v.front() == P{1, 10} && v.back() == P{4, 40}));

  const std::span<const P> view = v;
  assert(view.size() == 4 && view.data() == v.data() && v.span().data() == v.data());
  int sum = 0;
  for (const P& p : v)
    sum += p.b;
  assert(sum == 100);
  assert((std::ranges::contains(v, P{3, 30}) && !std::ranges::contains(v, P{3, 31})));
  assert(std::ranges::find(v, 2, &P::a) == v.begin() + 1);
  assert((v.find([](const P& p) { return p.b == 30; }) == &v[2]));
  assert((std::as_const(v).find([](const P& p) { return p.b == 99; }) == nullptr));

  v.remove_at(1);  // order kept
  assert(v.size() == 3 && v[0].a == 1 && v[1].a == 3 && v[2].a == 4);
  v.remove_at(7);  // out of range: nothing
  assert(v.size() == 3);
  assert((v.erase_if([](const P& p) { return p.a != 3; }) == 2 && v.size() == 1 && v[0] == P{3, 30}));
  assert((v.erase_if([](const P&) { return false; }) == 0));
  v.pop_back();
  v.pop_back();  // empty: nothing
  assert(v.empty());

  // truncate never grows
  v.push_back({7, 70});
  v.push_back({8, 80});
  v.truncate(1);
  v.truncate(3);
  assert(v.size() == 1);
  v.clear();

  // insert_evict_front: the oldest goes when full
  for (int i = 1; i <= 6; ++i)
    assert((v.insert_evict_front({i, 0}).a == i));
  assert(v.size() == 4 && v.front().a == 3 && v.back().a == 6);

  V w;
  w.push_back({9, 9});
  v.assign_active(w);
  assert((v.size() == 1 && v[0] == P{9, 9}));
  v.clear();
  assert(v.empty() && v.span().empty());

  // all of it at compile time
  constexpr int kSum = [] {
    FixedVec<int, 3> c;
    c.push_back(1);
    c.push_back(2);
    c.emplace_back(3);
    c.push_back(4);
    c.remove_at(0);
    int total = 0;
    for (const int x : c)
      total += x;
    return total * 10 + static_cast<int>(c.size());
  }();
  static_assert(kSum == 52);
}

static void test_containers() {
  FixedVec<int, 3> v;
  assert(v.push_back(10));
  assert(v.push_back(20));
  assert(v.push_back(30));
  assert(!v.push_back(40));
  assert(v.size() == 3 && v[1] == 20);

  enum class Flag : u32 { A = 1 << 0, B = 1 << 1 };
  BitFlags<Flag> f;
  f.set(Flag::A);
  assert(f.has(Flag::A) && !f.has(Flag::B));
  f.toggle(Flag::B);
  assert(f.has(Flag::B));
}

static void test_allocators() {
  alignas(16) std::array<u8, 256> scratch_mem{};
  ScratchArena arena(scratch_mem.data(), scratch_mem.size());
  void* p1 = arena.alloc(32, 16);
  void* p2 = arena.alloc(64, 32);
  assert(p1 != nullptr && p2 != nullptr);
  assert((reinterpret_cast<uptr>(p2) & 31u) == 0);
  assert(arena.alloc(200, 16) == nullptr);
  arena.reset();
  assert(arena.used() == 0);

  static FixedPool<1024> pool;
  pool.reset();
  const usize initial_free = pool.free_bytes();
  void* a = pool.alloc(128);
  void* b = pool.alloc(256);
  void* c = pool.alloc(128);
  assert(a && b && c && pool.owns(a) && pool.owns(b) && pool.owns(c));
  pool.free(b);
  pool.free(a);
  pool.free(c);
  assert(pool.free_bytes() == initial_free);

  // The pool: 16-byte headers, best fit, a freed block merged with both neighbours.
  assert(initial_free == 1024 - 16);
  u8* m1 = static_cast<u8*>(pool.alloc(64));
  u8* m2 = static_cast<u8*>(pool.alloc(256));
  u8* m3 = static_cast<u8*>(pool.alloc(64));
  u8* m4 = static_cast<u8*>(pool.alloc(128));
  u8* m5 = static_cast<u8*>(pool.alloc(16));
  assert(m2 == m1 + 64 + 16 && m3 == m2 + 256 + 16 && m4 == m3 + 64 + 16);
  pool.free(m2);
  pool.free(m4);
  u8* q = static_cast<u8*>(pool.alloc(100));  // the 128 hole fits best (first fit would take the 256 one)
  assert(q == m4);
  pool.shrink(q, 32);  // the tail goes back
  assert(pool.would_fit(256, [](const void*) noexcept { return false; }));
  assert(!pool.would_fit(600, [](const void*) noexcept { return false; }));
  assert(pool.would_fit(600, [&](const void* blk) noexcept { return blk == m3 || blk == q || blk == m5; }));
  pool.free(m1);
  pool.free(m3);
  pool.free(q);
  pool.free(m5);
  assert(pool.free_bytes() == initial_free);
}

static void test_binary() {
  std::array<u8, 16> buf{};
  BinaryWriter w(buf);
  assert(w.write_le<u32>(0x11223344u).has_value());
  assert(w.write_be<u16>(0xABCDu).has_value());
  assert(w.write_be<u32>(0x01020304u).has_value());
  assert(w.pos() == 10);

  BinaryReader r(w.written());
  auto v1 = r.read_le<u32>();
  assert(v1.has_value() && *v1 == 0x11223344u);
  auto b2 = r.read_bytes(2);
  assert(b2.has_value() && (*b2)[0] == 0xAB && (*b2)[1] == 0xCD);
  assert(r.skip(4).has_value());
  assert(r.eof());
  assert(!r.read_le<u8>().has_value());
}

static void test_triple_buffer() {
  TripleBuffer<int> tb;
  assert(!tb.acquire());
  tb.write_buf() = 42;
  tb.publish();
  assert(tb.acquire());
  assert(tb.read_buf() == 42);
  assert(!tb.acquire());
  tb.write_buf() = 99;
  tb.publish();
  tb.write_buf() = 100;
  tb.publish();
  assert(tb.acquire());
  assert(tb.read_buf() == 100);
}

static void test_state_machine_and_math() {
  using State = std::variant<int, f32>;
  State st = 7;
  int out = std::visit(Overloaded{[](int x) { return x * 2; }, [](f32) { return 0; }}, st);
  assert(out == 14);

  Vec3 a{1.0f, 2.0f, 3.0f};
  Vec3 b{4.0f, 5.0f, 6.0f};
  assert(a.dot(b) == 32.0f);
  assert(std::clamp(15, 0, 10) == 10);
}

static void test_cpp23_refactors() {
  // PT-02: non-throwing sv_slice
  assert(sv_slice("abcdef", 2, 3) == "cde");
  assert(sv_slice("abcdef", 10, 3) == "");
  assert(sv_slice("abcdef", 4) == "ef");

  // PT-05: FixedString self-aliasing & parse_i64 whitespace rejection
  FixedString<32> s("hello world");
  s.assign(sv_slice(s.view(), 6));
  assert(s == "world");
  assert(!parse_i64("-   5").has_value());
  assert(!parse_i64("+ 7").has_value());
  assert(parse_i64("  -42  ") == -42);

  // PT-07: BitFlags, BinaryWriter::write_be, FixedVec::emplace_back
  enum class Perm : u32 { R = 1, W = 2, X = 4 };
  BitFlags<Perm> f = Perm::R;
  f |= Perm::W;
  assert(f.has(Perm::R) && f.has(Perm::W) && !f.has(Perm::X));
  f &= ~BitFlags<Perm>(Perm::W);
  assert(f.has(Perm::R) && !f.has(Perm::W));

  std::array<u8, 8> raw{};
  BinaryWriter bw(raw);
  assert(bw.write_be<u32>(0x12345678u).has_value());
  assert(bw.write_be<u16>(0xABCDu).has_value());
  assert(raw[0] == 0x12 && raw[3] == 0x78 && raw[4] == 0xAB && raw[5] == 0xCD);

  FixedVec<int, 4> vec;
  assert(vec.emplace_back(10) != nullptr);
  assert(vec.emplace_back(20) != nullptr);
  assert(vec.front() == 10 && vec.back() == 20);

  // PT-08: StringSink formatting
  std::array<char, 64> buf{};
  StringSink sink(buf);
  sink.cat("v=", -12345, " hex=0x", Hex{0xABu, 4});
  assert(sink.view() == "v=-12345 hex=0x00AB");

  // PT-17: ScopeExit, ScopedHandle, GameBuf
  int closed = 0;
  {
    ScopeExit se([&] { ++closed; });
  }
  assert(closed == 1);
  {
    ScopeExit se([&] { ++closed; });
    se.release();
  }
  assert(closed == 1);
  {
    GameBuf gb = GameBuf::alloc(64, 16);
    assert(gb && gb.size() == 64);
    GameBuf moved = std::move(gb);
    assert(!gb && moved && moved.size() == 64);
  }
}

int main() {
  test_murmur3();
  test_fixed_string_and_parse();
  test_sink_numbers();
  test_fixed_vec();
  test_containers();
  test_allocators();
  test_binary();
  test_triple_buffer();
  test_state_machine_and_math();
  test_cpp23_refactors();
  std::printf("test_core: all checks passed\n");
  return 0;
}
