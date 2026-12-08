#include "features/debug/physdump.hpp"


#include "app/ui/builder.hpp"
#include "core/alloc.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/link.hpp"
#include "platform/fs.hpp"

namespace gz::features {

namespace {

constinit PhysDumpFeature g_physdump{};

}  // namespace

PhysDumpFeature& physdump_feature() noexcept { return g_physdump; }

bool PhysDumpFeature::dump(std::string_view name) noexcept {
  auto& fs = platform::sd_fs();
  (void)fs.create_dir("ootgz:/sloperinaGZ");
  (void)fs.create_dir("ootgz:/sloperinaGZ/dump");

  FixedString<128> path{};
  path.append("ootgz:/sloperinaGZ/dump/");
  path.append(name.empty() ? std::string_view{"scene"} : name);
  path.append(".phd");

  // A rare remote-only dump: the text is built on the heap, not the game thread's stack.
  auto buf = GameBuf::alloc(16 * 1024);
  if (!buf)
    return false;
  StringSink out({reinterpret_cast<char*>(buf.data()), buf.size()});
  const auto put_pos = [&out](Vec3 p) noexcept {
    for (const f32 v : {p.x, p.y, p.z}) {
      out.push_back(' ');
      out.append_fixed(v, 3);
    }
    out.push_back('\n');
  };
  out.append("# sloperinaGZ physdump\n");
  if (const auto lp = game::link_drawn_pos(); lp.has_value()) {
    out.append("link");
    put_pos(*lp);
  }
  game::for_each_actor([&](const game::ActorInfo& a) noexcept {
    out.append("actor ");
    out.append(a.name.view());
    put_pos(a.pos);
  });
  return fs.write_file(path.view(), {buf.data(), out.size()}).has_value();
}

void PhysDumpFeature::on_menu(app::MenuBuilder& /*root*/) noexcept {
  // Master exposes physics dump via remote control rather than as a debug menu item.
}

bool PhysDumpFeature::on_remote(std::string_view cmd, std::string_view args,
                                StringSink& out) noexcept {
  if (cmd != "physdump")
    return false;
  out.append(dump(args) ? "ok" : "err");
  return true;
}

}  // namespace gz::features
