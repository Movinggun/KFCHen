/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

template <typename FindProcess>
bool kfchen_kstuff_process_running(FindProcess find_process) {
  return find_process("kstuff.elf") > 0 ||
         find_process("kstuff-ng.elf") > 0;
}

template <typename CheckPatches, typename SleepOneSecond>
bool kfchen_wait_for_kernel_patches(CheckPatches check_patches,
                                    SleepOneSecond sleep_one_second,
                                    unsigned max_waits) {
  for (unsigned i = 0; i < max_waits; ++i) {
    sleep_one_second();
    if (check_patches())
      return true;
  }
  return false;
}
