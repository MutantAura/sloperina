#include "app/lang.hpp"

namespace gz::app {

namespace {
constinit LangTable g_lang{};
}

LangTable& lang_table() noexcept { return g_lang; }

bool LangTable::add(std::string_view en, std::string_view translated) noexcept {
  Entry e{};
  e.key.assign(en);
  e.val.assign(translated);
  return entries_.push_back(e);
}

std::string_view LangTable::translate(std::string_view en) const noexcept {
  for (const auto& e : entries_) {
    if (e.key.view() == en)
      return e.val.view();
  }
  return en;
}

}  // namespace gz::app
