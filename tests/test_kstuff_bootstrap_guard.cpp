/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "../source/bootstrapper/headers/kstuff_bootstrap_guard.hpp"

#include <cassert>
#include <cstring>

int main() {
  assert(kfchen_kstuff_process_running([](const char *name) {
    return std::strcmp(name, "kstuff.elf") == 0 ? 3 : -1;
  }));
  assert(kfchen_kstuff_process_running([](const char *name) {
    return std::strcmp(name, "kstuff-ng.elf") == 0 ? 4 : -1;
  }));
  assert(!kfchen_kstuff_process_running([](const char *) { return -1; }));

  unsigned waits = 0;
  assert(kfchen_wait_for_kernel_patches(
      [&] { return waits == 3; }, [&] { ++waits; }, 10));
  assert(waits == 3);

  waits = 0;
  assert(!kfchen_wait_for_kernel_patches(
      [] { return false; }, [&] { ++waits; }, 10));
  assert(waits == 10);
}
