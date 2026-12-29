/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "../../shellui/headers/kfchen_hook_broker.h"

#include <cstddef>
#include <cstdint>

inline constexpr unsigned kPayloadBrokerWaitStepMs = 100;
inline constexpr unsigned kPayloadBrokerWaitTimeoutMs = 60000;
inline constexpr unsigned kPayloadBrokerWaitSteps =
    kPayloadBrokerWaitTimeoutMs / kPayloadBrokerWaitStepMs;

inline bool payload_shellui_broker_candidate(const KFCHenHookBrokerV1 &page,
                                              uint64_t shellui_pid) {
  return page.magic == KFCHEN_HOOK_BROKER_MAGIC &&
         page.abi_version == KFCHEN_HOOK_BROKER_ABI &&
         page.struct_size >= offsetof(KFCHenHookBrokerV1, reserved) &&
         page.struct_size <= KFCHEN_HOOK_BROKER_PAGE_SIZE &&
         shellui_pid != 0 && page.shellui_pid == shellui_pid &&
         page.generation != 0 && page.heartbeat != 0 &&
         !(page.lease_state & KFCHEN_HOOK_BROKER_CLOSING) &&
         page.run_script_method && page.application_update_method &&
         page.run_script_detour && page.application_update_detour &&
         page.register_hooks && page.unregister_hooks &&
         page.console_log_method && page.console_log_detour;
}

inline bool payload_shellui_broker_advanced(const KFCHenHookBrokerV1 &before,
                                             const KFCHenHookBrokerV1 &after,
                                             uint64_t shellui_pid) {
  return payload_shellui_broker_candidate(before, shellui_pid) &&
         payload_shellui_broker_candidate(after, shellui_pid) &&
         before.generation == after.generation &&
         before.heartbeat != after.heartbeat;
}
