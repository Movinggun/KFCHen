/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "kfchen_hook_broker.h"
#include <unistd.h>

enum class KFCHenPriorPage { stale_or_empty, compatible, unsupported_live };

inline KFCHenPriorPage KFCHenBrokerPriorPage(
    const KFCHenHookBrokerV1 *broker, uint64_t current_pid) {
  if (!broker || broker->shellui_pid != current_pid)
    return KFCHenPriorPage::stale_or_empty;
  if (broker->magic != KFCHEN_HOOK_BROKER_MAGIC ||
      broker->abi_version != KFCHEN_HOOK_BROKER_ABI ||
      broker->struct_size != sizeof(*broker))
    return KFCHenPriorPage::unsupported_live;
  return KFCHenPriorPage::compatible;
}

// reserved[0] is sticky for this ShellUI process: once an external callback
// has registered, another in-process KFCHen injection must not unmap the
// current image. reserved[1] serializes registration with reload admission.
inline bool KFCHenBrokerLockControl(KFCHenHookBrokerV1 *broker) {
  if (!broker)
    return false;
  for (unsigned attempt = 0; attempt < 2000; ++attempt) {
    uint64_t unlocked = 0;
    if (__atomic_compare_exchange_n(&broker->reserved[1], &unlocked, 1, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
      return true;
    usleep(1000);
  }
  return false;
}

inline void KFCHenBrokerUnlockControl(KFCHenHookBrokerV1 *broker) {
  __atomic_store_n(&broker->reserved[1], 0, __ATOMIC_RELEASE);
}

// Caller holds the control lock. A refusal leaves the old page and hooks
// untouched; the old KFCHen image remains usable until full PS5 restart.
inline bool KFCHenBrokerAdmitReplacement(KFCHenHookBrokerV1 *broker) {
  if (__atomic_load_n(&broker->reserved[0], __ATOMIC_ACQUIRE))
    return false;
  __atomic_fetch_or(&broker->lease_state, KFCHEN_HOOK_BROKER_CLOSING,
                    __ATOMIC_ACQ_REL);
  return true;
}
