/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <stdint.h>

enum class KFCHenTargetEntryReason : uint8_t {
  clean,
  missing_method,
  protection_failed,
  non_executable,
  copyout_failed,
  jump_r11,
  jump_indirect,
  jump_relative,
  jump_short,
  jump_rax,
  push_ret,
  breakpoint,
  zero_entry,
  invalid_instruction,
};

struct KFCHenTargetProbe {
  KFCHenTargetEntryReason reason = KFCHenTargetEntryReason::missing_method;
  bool entry_valid = false;
  int first_protection = -1;
  int last_protection = -1;
  uint8_t entry[16]{};
};

inline bool kfchen_target_probe_retryable(KFCHenTargetEntryReason reason) {
  return reason == KFCHenTargetEntryReason::missing_method ||
         reason == KFCHenTargetEntryReason::protection_failed ||
         reason == KFCHenTargetEntryReason::copyout_failed;
}

// Resolve again after a transient JIT or memory-query failure. An occupied,
// non-executable, or otherwise unsupported entry is never retried or hooked.
template <typename Resolve, typename Check, typename Wait>
bool kfchen_probe_target_bounded(Resolve resolve, Check check, Wait wait,
                                 unsigned max_attempts, uint64_t *method,
                                 KFCHenTargetProbe *probe,
                                 unsigned *attempts = nullptr) {
  if (method)
    *method = 0;
  if (probe)
    *probe = {};
  if (attempts)
    *attempts = 0;
  for (unsigned attempt = 0; attempt < max_attempts; ++attempt) {
    const uint64_t candidate = resolve();
    KFCHenTargetProbe current{};
    const bool clean = check(candidate, &current);
    if (method)
      *method = candidate;
    if (probe)
      *probe = current;
    if (attempts)
      *attempts = attempt + 1;
    if (clean)
      return true;
    if (!kfchen_target_probe_retryable(current.reason))
      return false;
    if (attempt + 1 < max_attempts)
      wait();
  }
  return false;
}

inline KFCHenTargetEntryReason
kfchen_classify_target_entry(const uint8_t (&code)[16]) {
  if (code[0] == 0x49 && code[1] == 0xbb && code[10] == 0x41 &&
      code[11] == 0xff && code[12] == 0xe3)
    return KFCHenTargetEntryReason::jump_r11;
  if (code[0] == 0xff && code[1] == 0x25)
    return KFCHenTargetEntryReason::jump_indirect;
  if (code[0] == 0xe9)
    return KFCHenTargetEntryReason::jump_relative;
  if (code[0] == 0xeb)
    return KFCHenTargetEntryReason::jump_short;
  if (code[0] == 0x48 && code[1] == 0xb8 && code[10] == 0xff &&
      code[11] == 0xe0)
    return KFCHenTargetEntryReason::jump_rax;
  if (code[0] == 0x68 && code[5] == 0xc3)
    return KFCHenTargetEntryReason::push_ret;
  if (code[0] == 0xcc)
    return KFCHenTargetEntryReason::breakpoint;
  if (code[0] == 0)
    return KFCHenTargetEntryReason::zero_entry;
  if (code[0] == 0x0f && code[1] == 0x0b)
    return KFCHenTargetEntryReason::invalid_instruction;
  return KFCHenTargetEntryReason::clean;
}

inline const char *
kfchen_target_entry_reason_name(KFCHenTargetEntryReason reason) {
  switch (reason) {
  case KFCHenTargetEntryReason::clean:
    return "clean";
  case KFCHenTargetEntryReason::missing_method:
    return "missing_method";
  case KFCHenTargetEntryReason::protection_failed:
    return "protection_unavailable";
  case KFCHenTargetEntryReason::non_executable:
    return "non_executable";
  case KFCHenTargetEntryReason::copyout_failed:
    return "copyout_failed";
  case KFCHenTargetEntryReason::jump_r11:
    return "jump_r11";
  case KFCHenTargetEntryReason::jump_indirect:
    return "jump_indirect";
  case KFCHenTargetEntryReason::jump_relative:
    return "jump_relative";
  case KFCHenTargetEntryReason::jump_short:
    return "jump_short";
  case KFCHenTargetEntryReason::jump_rax:
    return "jump_rax";
  case KFCHenTargetEntryReason::push_ret:
    return "push_ret";
  case KFCHenTargetEntryReason::breakpoint:
    return "breakpoint";
  case KFCHenTargetEntryReason::zero_entry:
    return "zero_entry";
  case KFCHenTargetEntryReason::invalid_instruction:
    return "invalid_instruction";
  }
  return "unknown";
}

inline void kfchen_format_target_entry(const KFCHenTargetProbe &probe,
                                       char (&out)[33]) {
  if (!probe.entry_valid) {
    const char unavailable[] = "unavailable";
    for (unsigned i = 0; i < sizeof(unavailable); ++i)
      out[i] = unavailable[i];
    return;
  }
  static constexpr char hex[] = "0123456789abcdef";
  for (unsigned i = 0; i < 16; ++i) {
    out[2 * i] = hex[probe.entry[i] >> 4];
    out[2 * i + 1] = hex[probe.entry[i] & 15];
  }
  out[32] = 0;
}
