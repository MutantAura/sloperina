#include "features/saves/memfile.hpp"

#include <array>

#include "app/settings.hpp"
#include "app/ui/builder.hpp"
#include "core/string.hpp"
#include "features/scene/warp.hpp"
#include "game/gamedata.hpp"
#include "game/link.hpp"
#include "game/phive.hpp"
#include "platform/fs.hpp"

namespace gz::features {

namespace {
constinit MemfileFeature g_memfile{};

void act_save_0(void*) noexcept { (void)g_memfile.save_slot(0); }
void act_load_0(void*) noexcept { (void)g_memfile.load_slot(0); }
void act_save_1(void*) noexcept { (void)g_memfile.save_slot(1); }
void act_load_1(void*) noexcept { (void)g_memfile.load_slot(1); }
}  // namespace

MemfileFeature& memfile_feature() noexcept { return g_memfile; }

void MemfileFeature::clear_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots)
    return;
  auto& s = slots_[idx];
  if (s.gd_blob) {
    pool_.free(s.gd_blob);
    s.gd_blob = nullptr;
    s.gd_blob_size = 0;
  }
  s.occupied = false;
  s.map.clear();
}

bool MemfileFeature::save_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots)
    return false;
  auto gd = game::active_gamedata();
  if (!gd.has_value())
    return false;

  auto map = gd->get_str(game::field::kCurrentMap);
  if (!map.has_value() || map->empty())
    return false;

  clear_slot(idx);
  auto& s = slots_[idx];
  s.occupied = true;
  s.map = *map;
  if (auto p = game::link_drawn_pos(); p.has_value())
    s.pos = *p;
  if (auto hp = game::link_health(); hp.has_value() && hp->cur && hp->max) {
    s.hp_cur = *hp->cur;
    s.hp_max = *hp->max;
  }
  if (auto child = gd->get_bool(game::field::kIsChildhood); child.has_value())
    s.is_child = *child;
  return true;
}

bool MemfileFeature::load_slot(usize idx) noexcept {
  if (idx >= kMemfileSlots || !slots_[idx].occupied)
    return false;
  const auto& s = slots_[idx];
  if (auto gd = game::active_gamedata(); gd.has_value())
    (void)gd->set_bool(game::field::kIsChildhood, s.is_child);

  warp_feature().start_warp(s.map.view(), "StartPos_Default", false);
  Loading ld{};
  ld.slot_idx = idx;
  ld.settle.start(2 * kGameFps);
  state_ = ld;
  return true;
}

bool MemfileFeature::export_slot(usize idx, platform::IFileSystem& fs,
                                 std::string_view path) noexcept {
  if (idx >= kMemfileSlots || !slots_[idx].occupied)
    return false;
  auto* buf = static_cast<u8*>(pool_.alloc(65536));
  if (!buf)
    return false;
  auto sz = encode_szm(slots_[idx], {buf, 65536});
  bool ok = false;
  if (sz.has_value()) {
    (void)fs.create_dir(app::kSettingsDir);
    ok = fs.write_file(path, {buf, *sz}).has_value();
  }
  pool_.free(buf);
  return ok;
}

bool MemfileFeature::import_slot(usize idx, platform::IFileSystem& fs,
                                 std::string_view path) noexcept {
  if (idx >= kMemfileSlots)
    return false;
  auto* buf = static_cast<u8*>(pool_.alloc(65536));
  if (!buf)
    return false;
  auto n = fs.read_file(path, {buf, 65536});
  bool ok = false;
  if (n.has_value())
    ok = decode_szm({buf, *n}, slots_[idx], pool_).has_value();
  pool_.free(buf);
  return ok;
}

void MemfileFeature::on_frame(bool /*menu_open*/) noexcept {
  std::visit(
      Overloaded{
          [](Idle&) {},
          [&](Loading& ld) {
            if (!ld.settle.tick())
              return;
            const auto& s = slots_[ld.slot_idx];
            if (auto cct = game::link_cct(); cct.has_value()) {
              (void)game::cct_set_velocity(*cct, {0.0f, 0.0f, 0.0f});
              (void)game::cct_set_position(*cct, s.pos);
            }
            if (auto hp = game::link_health(); hp.has_value() && hp->cur && hp->max && s.hp_max > 0) {
              *hp->max = s.hp_max;
              *hp->cur = s.hp_cur;
            }
            state_ = Idle{};
          },
      },
      state_);
}

void MemfileFeature::on_menu(app::MenuBuilder& root) noexcept {
  root.submenu("memfiles", [](app::MenuBuilder& sub) {
    sub.action("save slot 0", act_save_0)
        .action("load slot 0", act_load_0)
        .action("save slot 1", act_save_1)
        .action("load slot 1", act_load_1);
  });
}

bool MemfileFeature::on_remote(std::string_view cmd, std::string_view args,
                               FixedString<512>& out) noexcept {
  if (!iequals(cmd, "memfile"))
    return false;
  const usize sp = args.find(' ');
  const std::string_view sub = (sp == std::string_view::npos) ? args : args.substr(0, sp);
  const std::string_view rest =
      (sp == std::string_view::npos) ? std::string_view{} : trim_ascii(args.substr(sp + 1));
  const usize idx = static_cast<usize>(parse_u64(rest, 10).value_or(0));

  if (iequals(sub, "save")) {
    out.append(save_slot(idx) ? "memfile saved\n" : "memfile save failed\n");
    return true;
  }
  if (iequals(sub, "load")) {
    out.append(load_slot(idx) ? "memfile loading\n" : "memfile load failed\n");
    return true;
  }
  out.append("err: memfile <save|load> <0..3>\n");
  return true;
}

}  // namespace gz::features
