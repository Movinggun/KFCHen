/*
 * KFCHen ShellUI hook broker ABI, version 2.
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: MIT OR GPL-3.0-or-later
 *
 * This header is intentionally C-compatible and has no nexHEN dependencies.
 * Callbacks run synchronously in ShellUI. Managed object pointers are valid
 * only for the duration of the callback; retain a GC handle if needed.
 */
#pragma once

#include <stdint.h>

#define KFCHEN_HOOK_BROKER_PATH "/system_tmp/KFCHen/shellui-hook-broker.v1"
#define KFCHEN_HOOK_BROKER_MAGIC UINT64_C(0x4b464348454e4831)
#define KFCHEN_HOOK_BROKER_ABI 2u
#define KFCHEN_HOOK_BROKER_PAGE_SIZE 4096u
#define KFCHEN_HOOK_BROKER_CLOSING (UINT64_C(1) << 63)
#define KFCHEN_HOOK_BROKER_LEASE_MASK (KFCHEN_HOOK_BROKER_CLOSING - 1u)
#define KFCHEN_HOOK_BROKER_MAX_SUBSCRIBERS 4u

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*KFCHenRunNextV1)(void *next_context, void *executor,
                                void *bundle);
typedef void (*KFCHenRunAroundV1)(void *user, void *executor, void *bundle,
                                  KFCHenRunNextV1 next,
                                  void *next_context);
typedef void (*KFCHenUpdateAfterV1)(void *user, void *application);
typedef void (*KFCHenConsoleNextV2)(void *next_context, void *message,
                                    int level, void *error, void *userarg);
/* Return 1 only when this callback consumed the message without next().
 * Returning 0 without next() forwards to the next handler automatically. */
typedef int (*KFCHenConsoleAroundV2)(void *user, void *message, int level,
                                     void *error, void *userarg,
                                     KFCHenConsoleNextV2 next,
                                     void *next_context);

typedef struct KFCHenHookSubscriptionV1 {
  uint32_t abi_version;
  uint32_t struct_size;
  KFCHenRunAroundV1 around_run_script;
  KFCHenUpdateAfterV1 after_application_update;
  void *user;
  KFCHenConsoleAroundV2 around_console_log;
} KFCHenHookSubscriptionV1;

/* Return zero on success. Registration of both callbacks is atomic. */
typedef int (*KFCHenRegisterHooksV1)(const KFCHenHookSubscriptionV1 *hooks,
                                     uint64_t *registration_token);
/* Waits until callbacks already in flight for this token have returned. */
typedef int (*KFCHenUnregisterHooksV1)(uint64_t registration_token);

typedef struct KFCHenHookBrokerV1 {
  uint64_t magic;
  uint32_t abi_version;
  uint32_t struct_size;
  uint64_t shellui_pid;
  uint64_t generation;
  /* Increments from the live UI-frame detour. Clients must observe a change
   * before trusting a file left behind by an earlier boot with the same PID. */
  uint64_t heartbeat;
  /* Atomic word: high bit closes registration; low bits count API leases
   * and callback dispatches. Clients CAS-increment before calling a pointer.
   * The owner closes the word and waits for zero before image unload. */
  uint64_t lease_state;
  uint64_t run_script_method;
  uint64_t application_update_method;
  uint64_t run_script_detour;
  uint64_t application_update_detour;
  KFCHenRegisterHooksV1 register_hooks;
  KFCHenUnregisterHooksV1 unregister_hooks;
  uint64_t console_log_method;
  uint64_t console_log_detour;
  uint64_t reserved[6];
} KFCHenHookBrokerV1;

/* The descriptor is a file-backed, shared mapping. A client must hold a
 * lease around each register/unregister function call, then release it.
 * Dispatchers hold the same lease while invoking callbacks. The owner closes
 * new leases and waits for the count to reach zero before unloading code. */
static inline int KFCHenBrokerTryLease(KFCHenHookBrokerV1 *broker,
                                      uint64_t generation) {
  if (!broker ||
      __atomic_load_n(&broker->generation, __ATOMIC_ACQUIRE) != generation)
    return 0;
  for (;;) {
    uint64_t state = __atomic_load_n(&broker->lease_state, __ATOMIC_ACQUIRE);
    if ((state & KFCHEN_HOOK_BROKER_CLOSING) ||
        (state & KFCHEN_HOOK_BROKER_LEASE_MASK) ==
            KFCHEN_HOOK_BROKER_LEASE_MASK)
      return 0;
    if (__atomic_compare_exchange_n(&broker->lease_state, &state, state + 1,
                                    0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
      if (__atomic_load_n(&broker->generation, __ATOMIC_ACQUIRE) == generation)
        return 1;
      __atomic_sub_fetch(&broker->lease_state, 1, __ATOMIC_RELEASE);
      return 0;
    }
  }
}

static inline void KFCHenBrokerReleaseLease(KFCHenHookBrokerV1 *broker) {
  __atomic_sub_fetch(&broker->lease_state, 1, __ATOMIC_RELEASE);
}

#ifdef __cplusplus
}
#endif
