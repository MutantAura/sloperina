#include "features/debug/physdump.hpp"

#include "core/alloc.hpp"
#include "core/string.hpp"
#include "game/actors.hpp"
#include "game/link.hpp"
#include "platform/fs.hpp"

namespace gz::features {

constinit PhysDumpFeature g_physdump{};

bool PhysDumpFeature::dump(std::string_view name) noexcept {
  auto& fs = platform::sd_fs();
  (void)platform::ensure_dir_path(fs, platform::sd_path<"dump">());

  FixedString<128> path{};
  path.cat(platform::sd_path<"dump">(), "/", name.empty() ? std::string_view{"scene"} : name, ".phd");

  // A rare remote-only dump: the text is built on the heap, not the game thread's stack.
  auto buf = GameBuf::alloc(16 * 1024);
  if (!buf)
    return false;
  StringSink out({reinterpret_cast<char*>(buf.data()), buf.size()});
  const auto put_pos = [&out](Vec3 p) noexcept {
    for (const f32 v : {p.x, p.y, p.z}) {
      out.cat(' ', Fixed{v, 3});
    }
    out.push_back('\n');
  };
  out.cat("# sloperinaGZ physdump\n");
  if (const auto lp = game::link_drawn_pos(); lp.has_value()) {
    out.cat("link");
    put_pos(*lp);
  }
  game::for_each_actor([&](const game::ActorInfo& a) noexcept {
    out.cat("actor ", a.name.view());
    put_pos(a.pos);
  });
  return fs.write_file(path.view(), {buf.data(), out.size()}).has_value();
}

bool PhysDumpFeature::on_remote(std::string_view cmd, std::string_view args,
                                StringSink& out) noexcept {
  if (cmd != "physdump")
    return false;
  out.cat(dump(args) ? "ok" : "err");
  return true;
}

}  // namespace gz::features
