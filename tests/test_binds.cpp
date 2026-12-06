#include <cassert>
#include <cstdio>

#include "app/binds.hpp"

using namespace gz;
using namespace gz::app;

int main() {
  BindManager bm;
  // Default MenuOpen is R | R3.
  assert(bm.mask(Command::MenuOpen) == (btn::R | btn::R3));

  // Holding only R arms the chord but does not fire.
  bm.update(btn::R);
  assert(!bm.triggered(Command::MenuOpen));

  // Adding R3 fires on the edge.
  bm.update(btn::R | btn::R3);
  assert(bm.triggered(Command::MenuOpen));

  // Holding both stays quiet (no repeat).
  bm.update(btn::R | btn::R3);
  assert(!bm.triggered(Command::MenuOpen));

  // Releasing R3 while keeping R re-arms; pressing R3 again fires again.
  bm.update(btn::R);
  assert(!bm.triggered(Command::MenuOpen));
  bm.update(btn::R | btn::R3);
  assert(bm.triggered(Command::MenuOpen));

  // Rebind MenuOpen to Plus.
  bm.set_mask(Command::MenuOpen, btn::Plus);
  bm.update(0);
  bm.update(btn::Plus);
  assert(bm.triggered(Command::MenuOpen));

  std::printf("test_binds: all checks passed\n");
  return 0;
}
