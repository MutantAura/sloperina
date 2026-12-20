#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "fakes/fake_fs.hpp"
#include "features/saves/memfile.hpp"
#include "render/ui_frame.hpp"

using namespace gz;
using namespace gz::features;

namespace {

MemfileSlot make_full_slot(MemfilePool& pool) {
  MemfileSlot s{};
  s.occupied = true;
  s.map.assign("Market_Child");
  s.start.assign("StartPos_Gate");
  s.x = 12.5;
  s.y = 34.0;
  s.z = -56.25;
  s.fx = 0.6;
  s.fz = 0.8;
  s.have_pos = true;
  s.have_life = true;
  s.life = 60;
  s.have_magic = true;
  s.magic = 48;
  s.have_time = true;
  s.time_sec = 43200;
  s.have_nayru = true;
  s.nayru_left = 120.5f;
  s.nayru_total = 300.0f;
  s.is_child = true;

  // GDAT with valid 0x01020304 magic
  s.save_buf = MemfileBuf::alloc(pool, 64);
  assert(s.save_buf);
  const u32 magic = kGdSaveMagic;
  std::memcpy(s.save_buf.data(), &magic, 4);
  for (usize i = 4; i < 64; ++i)
    s.save_buf.data()[i] = static_cast<u8>(i * 3 + 1);

  // SSCL
  s.s_scalars = MemfileBuf::alloc_array<SessionScalar>(pool, 2);
  assert(s.s_scalars);
  s.s_scalar_count = 2;
  auto* sc = s.s_scalars.as<SessionScalar>();
  sc[0] = SessionScalar{0x11223344u, static_cast<u8>(SessionKind::Bool), 1, {1}};
  sc[1] = SessionScalar{0x55667788u, static_cast<u8>(SessionKind::Int), 4, {0x2Au, 0, 0, 0}};

  // SSTR
  s.s_strs = MemfileBuf::alloc_array<SessionStr>(pool, 1);
  assert(s.s_strs);
  s.s_str_count = 1;
  auto* ss = s.s_strs.as<SessionStr>();
  ss[0] = SessionStr{0xAABBCCDDu, {}};
  std::memcpy(ss[0].val.data(), "HyruleField", 12);

  // CAMR
  s.have_camera = true;
  s.have_component = true;
  for (usize i = 0; i < kCameraBytes; ++i)
    s.camera[i] = static_cast<u8>(i & 0xFFu);
  s.comp_head[0] = 0x5Au;
  s.comp_turn[0] = 0xA5u;
  s.view = {1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f};
  s.camera_actions = 1;
  s.action_vtable[0] = 0x123456u;
  s.action_node_idx[0] = 7u;
  s.action[0][0] = 0x77u;

  // ACTR + ABBD
  s.have_actors = true;
  s.actors_truncated = false;
  s.actors = MemfileBuf::alloc_array<MemfileActor>(pool, 1);
  assert(s.actors);
  s.actor_count = 1;
  auto* ac = s.actors.as<MemfileActor>();
  ac[0] = MemfileActor{};
  ac[0].instance_id = 0x123456789ABCDEF0ull;
  ac[0].name_hash = 0xDEADBEEFu;
  ac[0].pos = {10.0f, 20.0f, 30.0f};
  ac[0].rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  ac[0].life = 15;
  ac[0].max_life = 20;
  ac[0].state = 2;
  ac[0].flags = kActorFLife | kActorFEnemy | kActorFBb;
  ac[0].bb_off = 0;
  ac[0].bb_len = 16;

  s.actor_bb = MemfileBuf::alloc(pool, 16);
  assert(s.actor_bb);
  for (usize i = 0; i < 16; ++i)
    s.actor_bb.data()[i] = static_cast<u8>(0xA0 + i);

  // CUCO
  s.cuccos = MemfileBuf::alloc_array<MemfileCucco>(pool, 1);
  assert(s.cuccos);
  s.cucco_count = 1;
  auto* cu = s.cuccos.as<MemfileCucco>();
  cu[0] = MemfileCucco{};
  cu[0].instance_id = 0x9988776655443322ull;
  cu[0].name_hash = 0xCAFEBABEu;
  cu[0].flags = kCuccoFHome | kCuccoFDrown | kCuccoFFade | kCuccoFWater;
  cu[0].home_pos = {1.5f, 2.5f, 3.5f};
  cu[0].active_node = 35u;
  cu[0].counter_val = 42.0f;
  cu[0].air_val = 5.0f;
  cu[0].landing_water_count = 2;
  cu[0].model_alpha = 0.5f;
  cu[0].water_1d0 = 1u;
  cu[0].water_190 = 1u;
  cu[0].water_depth = 0.45f;

  // HELD
  s.held.valid = true;
  s.held.instance_id = 0x9988776655443322ull;
  s.held.name_hash = 0xCAFEBABEu;
  std::memcpy(s.held.pack_name.data(), "Animal_Cucco", 13);
  s.held.pos = {12.5f, 35.5f, -56.25f};
  s.held.rot = {1, 0, 0, 0, 1, 0, 0, 0, 1};
  s.held.flags = kHeldFLife | kHeldFCucco;
  s.held.life = 10;
  s.held.max_life = 10;
  s.held.actor_bb = MemfileBuf::alloc(pool, 12);
  s.held.ai_bb = MemfileBuf::alloc(pool, 14);
  s.held.actor_bb.data()[0] = 0x11;
  s.held.ai_bb.data()[0] = 0x22;
  s.held.cucco = cu[0];

  // XTRA
  s.have_vel = true;
  s.vel = {1.0f, -2.5f, 3.25f};
  s.have_fall = true;
  s.fall = {10.0f, 12.0f, 2.0f, 4.0f, 9.0f, 3.0f};
  s.have_savepos = true;
  s.savepos_a[0] = 0x33;
  s.savepos_b[0] = 0x44;
  s.have_restart = true;
  s.player_restart[0] = 0x55;
  s.have_rng = true;
  s.rng = {1, 2, 3, 4};
  s.have_void_ring = true;
  s.void_ring_hit = 1;
  s.void_ring_point = {100.0f, 5.0f, -200.0f};
  s.void_ring_origin = {96.0f, 0.0f, -204.0f};
  s.void_ring_cell = {2, 0, -4};
  s.void_ring_face = 3;
  s.void_ring_phase = 7;

  return s;
}

// The fake file system, except that a folder that isn't there can't be opened (as on the card).
class StrictFs final : public platform::IFileSystem {
 public:
  test::FakeFileSystem fake;
  bool mount() noexcept override { return fake.mount(); }
  bool is_mounted() const noexcept override { return fake.is_mounted(); }
  Result<void, platform::FsError> create_dir(std::string_view p) noexcept override { return fake.create_dir(p); }
  Result<void, platform::FsError> delete_file(std::string_view p) noexcept override { return fake.delete_file(p); }
  Result<void, platform::FsError> create_file(std::string_view p, i64 n) noexcept override {
    return fake.create_file(p, n);
  }
  Result<platform::FsFileHandle, platform::FsError> open_file(std::string_view p,
                                                              platform::OpenModes m) noexcept override {
    return fake.open_file(p, m);
  }
  Result<i64, platform::FsError> file_size(platform::FsFileHandle h) noexcept override { return fake.file_size(h); }
  Result<usize, platform::FsError> read_at(platform::FsFileHandle h, i64 off, std::span<u8> o) noexcept override {
    return fake.read_at(h, off, o);
  }
  Result<void, platform::FsError> write_at(platform::FsFileHandle h, i64 off, std::span<const u8> d,
                                           bool flush) noexcept override {
    return fake.write_at(h, off, d, flush);
  }
  void close_file(platform::FsFileHandle h) noexcept override { fake.close_file(h); }
  Result<platform::FsDirHandle, platform::FsError> open_dir(std::string_view p,
                                                            platform::OpenDirMode m) noexcept override {
    if (!fake.exists(p) && p != kSzmDir)
      return Err(platform::FsError::NotFound);
    return fake.open_dir(p, m);
  }
  Result<usize, platform::FsError> read_dir(platform::FsDirHandle h, std::span<platform::DirEntry> o) noexcept override {
    return fake.read_dir(h, o);
  }
  void close_dir(platform::FsDirHandle h) noexcept override { fake.close_dir(h); }
  Result<void, platform::FsError> delete_tree(std::string_view p) noexcept override { return fake.delete_tree(p); }
  bool can_delete_tree() const noexcept override { return fake.can_delete_tree(); }
};


// --- .szm files from a later version -------------------------------------------------------------

u32 get32(std::span<const u8> b, usize at) {
  u32 v;
  std::memcpy(&v, b.data() + at, 4);
  return v;
}
void put32(std::vector<u8>& b, usize at, u32 v) { std::memcpy(b.data() + at, &v, 4); }
void push32(std::vector<u8>& b, u32 v) {
  const u8* p = reinterpret_cast<const u8*>(&v);
  b.insert(b.end(), p, p + 4);
}
void push_pad(std::vector<u8>& b, usize n) { b.insert(b.end(), n, 0xEE); }

// Records [record size][records...] after `skip` bytes, each grown by `extra` bytes.
std::vector<u8> grow_records(std::span<const u8> body, usize skip, u32 extra) {
  std::vector<u8> out(body.begin(), body.begin() + static_cast<long>(skip));
  const u32 record = get32(body, skip);
  push32(out, record + extra);
  for (usize at = skip + 4; at + record <= body.size(); at += record) {
    out.insert(out.end(), body.begin() + static_cast<long>(at), body.begin() + static_cast<long>(at + record));
    push_pad(out, extra);
  }
  return out;
}

// The CAMR section as a later version might write it: the camera's bytes grown (or, with
// short_camera, one byte short of this version's), each action entry and the section grown.
std::vector<u8> grow_camera(std::span<const u8> body, bool short_camera, u32 extra) {
  std::vector<u8> out;
  usize at = 0;
  out.push_back(body[at++]);  // flags
  const u32 cam_len = get32(body, at);
  assert(cam_len == kCameraBytes);
  at += 4;
  if (short_camera) {
    push32(out, cam_len - 1);
    out.insert(out.end(), body.begin() + static_cast<long>(at), body.begin() + static_cast<long>(at + cam_len - 1));
  } else {
    push32(out, cam_len + extra);
    out.insert(out.end(), body.begin() + static_cast<long>(at), body.begin() + static_cast<long>(at + cam_len));
    push_pad(out, extra);
  }
  at += cam_len;
  for (int blob = 0; blob < 2; ++blob) {  // the component's head and turn
    const u32 len = get32(body, at);
    out.insert(out.end(), body.begin() + static_cast<long>(at), body.begin() + static_cast<long>(at + 4 + len));
    at += 4 + len;
  }
  const usize view_and_count = 6 * sizeof(f32) + 1;
  out.insert(out.end(), body.begin() + static_cast<long>(at), body.begin() + static_cast<long>(at + view_and_count));
  const u8 actions = body[at + view_and_count - 1];
  at += view_and_count;
  for (u8 i = 0; i < actions; ++i) {
    const u32 len = get32(body, at);
    push32(out, len + extra);
    out.insert(out.end(), body.begin() + static_cast<long>(at + 4), body.begin() + static_cast<long>(at + 4 + len));
    push_pad(out, extra);
    at += 4 + len;
  }
  assert(at == body.size());
  push_pad(out, extra);
  return out;
}

// A file as a later version might write it: a grown header; grown scalar, string, actor and Cucco
// records; an unknown section; grown state and camera sections.
std::vector<u8> later_szm(std::span<const u8> file, bool short_camera, u16 format) {
  constexpr u32 kExtra = 8;
  u16 head = 0;
  std::memcpy(&head, file.data() + 6, 2);
  std::vector<u8> out(file.begin(), file.begin() + head);
  push_pad(out, kExtra);  // a header field added later
  const u16 grown_head = static_cast<u16>(head + kExtra);
  std::memcpy(out.data() + 4, &format, 2);
  std::memcpy(out.data() + 6, &grown_head, 2);
  usize at = head;
  while (at + 8 <= file.size()) {
    const u32 tag = get32(file, at);
    const u32 size = get32(file, at + 4);
    const auto body = file.subspan(at + 8, size);
    at += 8 + size;
    std::vector<u8> grown;
    if (tag == szm::kScalars || tag == szm::kStrings || tag == szm::kCucco)
      grown = grow_records(body, 0, kExtra);
    else if (tag == szm::kActors)
      grown = grow_records(body, 1, kExtra);
    else if (tag == szm::kCamera)
      grown = grow_camera(body, short_camera, kExtra);
    else
      grown.assign(body.begin(), body.end());
    if (tag == szm::kState)
      push_pad(grown, kExtra);  // a field added later
    push32(out, tag);
    push32(out, static_cast<u32>(grown.size()));
    out.insert(out.end(), grown.begin(), grown.end());
    if (tag == szm::kStrings) {  // a section this version doesn't know
      push32(out, szm_tag('N', 'E', 'W', '!'));
      push32(out, 16);
      push_pad(out, 16);
    }
  }
  assert(at == file.size());
  const u32 body_size = static_cast<u32>(out.size() - grown_head);
  put32(out, 8, body_size);
  put32(out, 12, szm_crc32({out.data() + grown_head, body_size}));
  return out;
}

void test_later_versions(MemfilePool& pool) {
  MemfileSlot src = make_full_slot(pool);
  src.camera_actions = 2;
  src.action_vtable[1] = 0x654321u;
  src.action_node_idx[1] = 9u;
  src.action[1][0x150] = 0x42;
  auto encoded = encode_szm_alloc(src, "later", "1.0.0", "v9.9.9-later", pool);
  assert(encoded.has_value());
  const std::vector<u8> file(encoded->data(), encoded->data() + encoded->size());

  // everything grown: read as far as this version knows
  auto later = later_szm(file, false, get32(file, 4) & 0xFFFFu);
  assert(later.size() > file.size());
  MemfileSlot dst{};
  assert(decode_szm(later, dst, "1.0.0", pool).has_value());
  assert(dst.save_buf && dst.save_buf.size() == src.save_buf.size() &&
         std::memcmp(dst.save_buf.data(), src.save_buf.data(), src.save_buf.size()) == 0);
  assert(dst.s_scalar_count == 2);
  const auto* sa = src.s_scalars.as<SessionScalar>();
  const auto* sb = dst.s_scalars.as<SessionScalar>();
  assert(sb[0].hash == sa[0].hash && sb[0].val == sa[0].val && sb[1].kind == sa[1].kind && sb[1].val == sa[1].val);
  assert(dst.s_str_count == 1 && std::string_view(dst.s_strs.as<SessionStr>()[0].val.data()) == "HyruleField");
  assert(dst.have_pos && dst.x == src.x && dst.z == src.z && dst.have_life && dst.life == src.life);
  assert(dst.have_time && dst.time_sec == src.time_sec && dst.is_child == src.is_child && dst.have_nayru);
  assert(dst.have_camera && dst.have_component && dst.camera == src.camera && dst.view == src.view);
  assert(dst.camera_actions == 2 && dst.action_vtable[1] == 0x654321u && dst.action_node_idx[1] == 9u &&
         dst.action[1][0x150] == 0x42 && dst.action[0][0] == 0x77);
  assert(dst.map == "Market_Child" && dst.start == "StartPos_Gate");
  assert(dst.have_actors && dst.actor_count == 1 &&
         dst.actors.as<MemfileActor>()[0].instance_id == 0x123456789ABCDEF0ull &&
         dst.actors.as<MemfileActor>()[0].life == 15);
  assert(dst.cucco_count == 1 && dst.cuccos.as<MemfileCucco>()[0].water_depth == 0.45f);
  assert(dst.have_vel && dst.vel.y == -2.5f && dst.have_void_ring && dst.void_ring_phase == 7);
  dst.clear();

  // camera bytes shorter than this version's: loads, without the camera
  later = later_szm(file, true, get32(file, 4) & 0xFFFFu);
  assert(decode_szm(later, dst, "1.0.0", pool).has_value());
  assert(dst.occupied && dst.have_pos && !dst.have_camera && dst.camera_actions == 0);
  dst.clear();

  // format 1 (test builds) and a newer format: refused
  later = later_szm(file, false, 1);
  assert(decode_szm(later, dst, "1.0.0", pool).error() == SzmError::OldTestBuild);
  dst.clear();
  later = later_szm(file, false, static_cast<u16>((get32(file, 4) & 0xFFFFu) + 1));
  assert(decode_szm(later, dst, "1.0.0", pool).error() == SzmError::NeedsNewerSloperina);
  dst.clear();
  src.clear();
  std::puts("PASS: .szm from later versions (grown header, records, blobs, entries, sections), short camera, formats");
}

// --- memfile folders --------------------------------------------------------------------------------

void clear_notices() {
  render::LogFrame lf{};
  for (int i = 0; i < 2000; i++)
    render::tick_notices(lf);
}
// Whether a notice showing now reads `text`, and the notices cleared.
bool noticed(std::string_view text) {
  render::LogFrame lf{};
  render::tick_notices(lf);
  bool seen = false;
  for (usize i = 0; i < lf.count; i++)
    seen = seen || std::string_view(lf.entries[i].text.data()) == text.substr(0, 48);  // a log line's width
  clear_notices();
  return seen;
}

void test_folders(MemfileFeature& mf) {
  StrictFs fs;
  assert(fs.mount());
  mf.slot_mut(0) = make_full_slot(mf.pool());
  mf.browse_top(fs);
  clear_notices();
  const std::string top(kSzmDir);

  // folders: made, cleaned; the same name again, no name: refused
  assert(mf.make_folder("Bosses", fs) && fs.fake.exists(top + "/Bosses"));
  assert(!mf.make_folder("Bosses", fs) && noticed("Bosses is already a folder here"));
  assert(!mf.make_folder("  ..", fs) && noticed("no name: no folder made"));
  assert(mf.make_folder("a/b:c", fs) && fs.fake.exists(top + "/a_b_c"));
  assert(!mf.delete_folder(fs) && noticed("the top folder can't be deleted"));

  // the top: folders first (A to Z), then the files
  assert(mf.export_named(0, "zz root", fs));
  assert(mf.list_files(fs) == 3 && mf.folder_count() == 2);
  assert(mf.file_name(0) == "a_b_c" && mf.file_name(1) == "Bosses" && mf.file_name(2) == "zz root");
  assert(!mf.import_listed(0, 1, fs) && !mf.slot(1).occupied);  // a folder isn't a file

  // into a folder: exports go there, imports come from there
  assert(mf.browse_into(1, fs) && mf.browsing() == "Bosses");
  assert(mf.export_named(0, "ganon", fs) && fs.fake.exists(top + "/Bosses/ganon.szm"));
  assert(mf.make_folder("Phase 2", fs) && fs.fake.exists(top + "/Bosses/Phase 2"));
  assert(mf.list_files(fs) == 2 && mf.folder_count() == 1);
  assert(mf.file_name(0) == "Phase 2" && mf.file_name(1) == "ganon");
  assert(mf.import_listed(1, 2, fs) && mf.slot(2).occupied && mf.slot(2).x == mf.slot(0).x);

  // delete one file: only a file, from the folder looked at; the list without it
  assert(mf.export_named(0, "spare", fs) && mf.list_files(fs) == 3 && mf.file_name(2) == "spare");
  assert(!mf.delete_listed(0, fs) && fs.fake.exists(top + "/Bosses/Phase 2"));  // a folder: no
  assert(mf.delete_listed(2, fs) && !fs.fake.exists(top + "/Bosses/spare.szm") &&
         fs.fake.exists(top + "/Bosses/ganon.szm"));
  assert(mf.file_count() == 2 && mf.file_name(1) == "ganon" && !mf.delete_listed(2, fs));

  // up stops at the top
  assert(mf.browse_into(0, fs) && mf.browsing() == "Bosses/Phase 2");
  mf.browse_up(fs);
  assert(mf.browsing() == "Bosses");
  mf.browse_up(fs);
  assert(mf.browsing().empty());
  mf.browse_up(fs);
  assert(mf.browsing().empty());

  // delete a folder: it and everything in it, then up a folder
  assert(mf.list_files(fs) == 3 && mf.browse_into(1, fs));
  assert(mf.delete_folder(fs) && mf.browsing().empty() && noticed("folder deleted"));
  assert(!fs.fake.exists(top + "/Bosses") && !fs.fake.exists(top + "/Bosses/Phase 2") &&
         !fs.fake.exists(top + "/Bosses/ganon.szm") && fs.fake.exists(top + "/zz root.szm"));
  assert(mf.list_files(fs) == 2 && mf.folder_count() == 1);

  // too deep: a folder past kMemfileFolderLen isn't made
  const std::string_view long_name = "abcdefghijklmnopqrstuvwxyz0123";
  static_assert(kMemfileNameMax == 30);
  usize depth = 0;
  for (;; depth++) {
    if (!mf.make_folder(long_name, fs))
      break;
    assert(mf.list_files(fs) >= 1 && mf.browse_into(0, fs));
  }
  assert(depth == kMemfileFolderLen / (kMemfileNameMax + 1) && noticed("that folder would be too deep"));
  mf.browse_top(fs);
  mf.clear_slot(0);
  mf.clear_slot(2);
  std::puts("PASS: memfile folders: make, list, export/import in one, delete a file, up to the top, delete a tree, depth");
}

}  // namespace

int main() {
  static MemfileFeature mf;
  mf.pool().reset();
  const usize initial_free = mf.pool().free_bytes();

  // 1. Test PoolBuf RAII & shrink.
  {
    auto b = MemfileBuf::alloc(mf.pool(), 4096);
    assert(b && b.size() == 4096);
    b.shrink(256);
    assert(b.size() == 256);
    assert(mf.pool().free_bytes() > initial_free - 1024);
  }
  assert(mf.pool().free_bytes() == initial_free);

  // 2. Full 10-section SZMF v2 encode/decode round-trip.
  {
    MemfileSlot src = make_full_slot(mf.pool());
    auto encoded = encode_szm_alloc(src, "test_export", "1.0.0", "0.9.0", mf.pool());
    assert(encoded.has_value());
    assert(encoded->size() >= kSzmHeaderMin + 64);
    assert(std::memcmp(encoded->data(), "SZMF", 4) == 0);

    MemfileSlot dst{};
    auto dec = decode_szm(encoded->span(), dst, "1.0.0", mf.pool());
    assert(dec.has_value() && dst.occupied && dst.map == "Market_Child");

    // 3. Version & integrity guards.
    std::vector<u8> copy(encoded->data(), encoded->data() + encoded->size());

    // Truncated header
    assert(decode_szm({copy.data(), 10}, dst, "1.0.0", mf.pool()).error() == SzmError::NotAMemfile);

    // Bad magic
    copy[0] ^= 0xFF;
    assert(decode_szm(copy, dst, "1.0.0", mf.pool()).error() == SzmError::NotAMemfile);
    copy[0] ^= 0xFF;

    // Newer format (format = 99)
    copy[4] = 99;
    copy[5] = 0;
    assert(decode_szm(copy, dst, "1.0.0", mf.pool()).error() == SzmError::NeedsNewerSloperina);

    // Older test build (format = 1)
    copy[4] = 1;
    assert(decode_szm(copy, dst, "1.0.0", mf.pool()).error() == SzmError::OldTestBuild);
    copy[4] = 2;

    // Wrong game version
    assert(decode_szm(copy, dst, "1.1.1", mf.pool()).error() == SzmError::WrongGameVersion);

    // Damaged CRC
    copy.back() ^= 0x01;
    assert(decode_szm(copy, dst, "1.0.0", mf.pool()).error() == SzmError::Damaged);
    copy.back() ^= 0x01;

    // CRC-valid but badly built: the body changed and its size and CRC put right after.
    const auto reseal = [](std::vector<u8>& f) {
      u16 head = 0;
      std::memcpy(&head, f.data() + 6, 2);
      const u32 body = static_cast<u32>(f.size() - head);
      std::memcpy(f.data() + 8, &body, 4);
      const u32 crc = szm_crc32({f.data() + head, body});
      std::memcpy(f.data() + 12, &crc, 4);
    };
    const auto section = [](std::vector<u8>& f, u32 tag, u32 size, std::span<const u8> bytes) {
      const u8* t = reinterpret_cast<const u8*>(&tag);
      const u8* n = reinterpret_cast<const u8*>(&size);
      f.insert(f.end(), t, t + 4);
      f.insert(f.end(), n, n + 4);
      f.insert(f.end(), bytes.begin(), bytes.end());
    };
    {  // a last section shorter than its size says
      std::vector<u8> bad = copy;
      const std::array<u8, 4> four{1, 2, 3, 4};
      section(bad, szm::kExtra, 1000, four);
      reseal(bad);
      assert(decode_szm(bad, dst, "1.0.0", mf.pool()).error() == SzmError::Damaged);
    }
    {  // a second game data section
      std::vector<u8> bad = copy;
      std::array<u8, 16> gd{};
      std::memcpy(gd.data(), &kGdSaveMagic, 4);
      section(bad, szm::kGameData, static_cast<u32>(gd.size()), gd);
      reseal(bad);
      assert(decode_szm(bad, dst, "1.0.0", mf.pool()).error() == SzmError::UnreadableGameData);
    }
    {  // the sections cut short (no room for a section's head) and no state
      u16 head = 0;
      std::memcpy(&head, copy.data() + 6, 2);
      std::vector<u8> bad(copy.begin(), copy.begin() + head);
      bad.push_back(0x47);
      reseal(bad);
      assert(decode_szm(bad, dst, "1.0.0", mf.pool()).error() == SzmError::Damaged);
    }
    // The file as encoded still decodes after all that.
    assert(decode_szm(copy, dst, "1.0.0", mf.pool()).has_value());

    // 4. SD folder browser & 5-slot export/import via FakeFileSystem.
    StrictFs fs;
    mf.slot_mut(0) = std::move(src);
    // No SD card: nothing is made, exported or listed.
    assert(!mf.make_folder("bosses", fs) && mf.list_files(fs) == 0);
    assert(!mf.export_named(0, "market_run", fs));
    assert(fs.mount());
    assert(mf.make_folder("bosses", fs));
    assert(!mf.make_folder("bosses", fs));  // already a folder here
    assert(mf.list_files(fs) == 1 && mf.folder_count() == 1);
    assert(mf.file_name(0) == "bosses");
    assert(mf.browse_into(0, fs));
    assert(mf.browsing() == "bosses");
    // The name is cleaned: leading spaces, bad characters, trailing dots and spaces.
    assert(mf.export_named(0, "  market:run. ", fs));
    assert(mf.list_files(fs) == 1 && mf.folder_count() == 0);
    assert(mf.file_name(0) == "market_run");
    // An existing file is never replaced.
    assert(!mf.export_named(0, "market_run", fs));
    assert(!mf.make_folder("..", fs));
    // .szm in any case is listed, sorted without regard to case.
    const std::array<u8, 4> junk{};
    assert(fs.fake.write_file(std::string(kSzmDir) + "/bosses/Ozone.SZM", junk).has_value());
    assert(mf.list_files(fs) == 2 && mf.file_name(1) == "Ozone");
    assert(mf.import_listed(0, 4, fs));
    assert(mf.slot(4).occupied && mf.slot(4).map == "Market_Child");
    assert(mf.delete_listed(0, fs));
    assert(mf.file_count() == 1);
    assert(mf.delete_folder(fs));
    assert(mf.browsing().empty());

    mf.clear_slot(0);
    mf.clear_slot(4);
    dst.clear();
  }

  test_later_versions(mf.pool());
  test_folders(mf);

  // Every PoolBuf freed back to full capacity.
  assert(mf.pool().free_bytes() == initial_free);

  std::printf("test_memfile: all checks passed\n");
  return 0;
}
