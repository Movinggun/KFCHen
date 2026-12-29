/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#ifdef __PROSPERO__

#include "kfchen_hook_broker.h"
#include "kfchen_hook_broker_internal.h"
#include "kfchen_broker_lifecycle.hpp"
#include "kfchen_hook_dispatch.hpp"

#include "log.h"
#include "system_includes.h"

#include <cstring>
#include <ctime>

namespace {
KFCHenHookBrokerV1 *page = nullptr;
KFCHenHookDispatch subscribers;
uint64_t generation = 0;
uint64_t run_method = 0, run_detour = 0;
uint64_t update_method = 0, update_detour = 0;
uint64_t console_method = 0, console_detour = 0;

uint64_t make_generation(uint64_t previous) {
  timespec realtime{}, monotonic{};
  clock_gettime(CLOCK_REALTIME, &realtime);
  clock_gettime(CLOCK_MONOTONIC, &monotonic);
  uint64_t value = (uint64_t)realtime.tv_sec * UINT64_C(1000000007) ^
                   (uint64_t)realtime.tv_nsec ^
                   ((uint64_t)monotonic.tv_sec << 29) ^
                   ((uint64_t)monotonic.tv_nsec << 1) ^
                   (uint64_t)(uintptr_t)&make_generation ^
                   ((uint64_t)getpid() << 45) ^ (previous + 1);
  if (!value || value == previous)
    value = previous + 1;
  return value;
}

bool acquire_page() {
  return KFCHenBrokerTryLease(page, generation) != 0;
}

void release_page() {
  KFCHenBrokerReleaseLease(page);
}

int register_hooks(const KFCHenHookSubscriptionV1 *hooks, uint64_t *token) {
  if (!page || !KFCHenBrokerLockControl(page))
    return -3;
  if (__atomic_load_n(&page->generation, __ATOMIC_ACQUIRE) != generation ||
      (__atomic_load_n(&page->lease_state, __ATOMIC_ACQUIRE) &
       KFCHEN_HOOK_BROKER_CLOSING)) {
    KFCHenBrokerUnlockControl(page);
    return -3;
  }
  const int result = subscribers.add(hooks, generation, token);
  if (result == 0)
    __atomic_store_n(&page->reserved[0], 1, __ATOMIC_RELEASE);
  KFCHenBrokerUnlockControl(page);
  return result;
}

int unregister_hooks(uint64_t token) {
  if (!page || __atomic_load_n(&page->generation, __ATOMIC_ACQUIRE) !=
                   generation)
    return -3;
  return subscribers.remove(token);
}

bool close_previous(KFCHenHookBrokerV1 *mapped) {
  const auto prior = KFCHenBrokerPriorPage(mapped, (uint64_t)getpid());
  if (prior == KFCHenPriorPage::stale_or_empty)
    return true;
  if (prior == KFCHenPriorPage::unsupported_live) {
    hen_log(WARN, "[KFCHen broker] This ShellUI has a different broker ABI; "
                  "restart PS5 before changing KFCHen builds");
    return false;
  }
  if (!KFCHenBrokerLockControl(mapped))
    return false;
  if (!KFCHenBrokerAdmitReplacement(mapped)) {
    KFCHenBrokerUnlockControl(mapped);
    hen_log(WARN, "[KFCHen broker] Store ELF has used ShellUI callbacks; "
                  "keeping the active image. Restart PS5 before updating "
                  "KFCHen");
    return false;
  }
  KFCHenBrokerUnlockControl(mapped);
  for (unsigned i = 0; i < 2000; ++i) {
    if ((__atomic_load_n(&mapped->lease_state, __ATOMIC_ACQUIRE) &
         KFCHEN_HOOK_BROKER_LEASE_MASK) == 0)
      return true;
    usleep(1000);
  }
  hen_log(ERROR, "[KFCHen broker] A previous ShellUI callback is still active; "
                 "refusing to unmap its image");
  return false;
}

using NativeRun = void (*)(MonoObject *, MonoObject *);
using NativeConsole = void (*)(MonoString *, int, void *, void *);
void call_original(void *context, void *executor, void *bundle) {
  auto *original = static_cast<NativeRun *>(context);
  (*original)(static_cast<MonoObject *>(executor),
              static_cast<MonoObject *>(bundle));
}
void call_console_original(void *context, void *message, int level,
                           void *error, void *userarg) {
  auto *original = static_cast<NativeConsole *>(context);
  (*original)(static_cast<MonoString *>(message), level, error, userarg);
}
} // namespace

bool kfchen_broker_prepare() {
  if (mkdir("/system_tmp/KFCHen", 0777) != 0 && errno != EEXIST) {
    hen_log(ERROR, "[KFCHen broker] Could not create rendezvous directory");
    return false;
  }
  const int fd = open(KFCHEN_HOOK_BROKER_PATH, O_CREAT | O_RDWR, 0666);
  if (fd < 0)
    return false;
  struct stat file_info{};
  if (fstat(fd, &file_info) != 0 ||
      (file_info.st_size != 0 &&
       file_info.st_size != KFCHEN_HOOK_BROKER_PAGE_SIZE)) {
    hen_log(WARN, "[KFCHen broker] Existing broker page has an unknown size; "
                  "restart PS5 before changing KFCHen builds");
    close(fd);
    return false;
  }
  if (file_info.st_size == 0 &&
      ftruncate(fd, KFCHEN_HOOK_BROKER_PAGE_SIZE) != 0) {
    close(fd);
    return false;
  }
  void *mapped = mmap(nullptr, KFCHEN_HOOK_BROKER_PAGE_SIZE,
                      PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  if (mapped == MAP_FAILED)
    return false;
  auto *candidate = static_cast<KFCHenHookBrokerV1 *>(mapped);
  const uint64_t previous = candidate->generation;
  if (!close_previous(candidate)) {
    munmap(mapped, KFCHEN_HOOK_BROKER_PAGE_SIZE);
    return false;
  }
  page = candidate;
  generation = make_generation(previous);
  std::memset(page, 0, sizeof(*page));
  page->magic = KFCHEN_HOOK_BROKER_MAGIC;
  page->abi_version = KFCHEN_HOOK_BROKER_ABI;
  page->struct_size = sizeof(*page);
  page->shellui_pid = (uint64_t)getpid();
  page->generation = generation;
  __atomic_store_n(&page->lease_state, KFCHEN_HOOK_BROKER_CLOSING,
                   __ATOMIC_RELEASE);
  return true;
}

void kfchen_broker_set_run_target(uint64_t method, uint64_t detour) {
  run_method = method;
  run_detour = detour;
}

void kfchen_broker_set_update_target(uint64_t method, uint64_t detour) {
  update_method = method;
  update_detour = detour;
}

void kfchen_broker_set_console_target(uint64_t method, uint64_t detour) {
  console_method = method;
  console_detour = detour;
}

bool kfchen_broker_target_clean(uint64_t method, KFCHenTargetProbe *probe) {
  if (probe)
    *probe = {};
  if (!method) {
    if (probe)
      probe->reason = KFCHenTargetEntryReason::missing_method;
    return false;
  }
  // The SDK's protection query is for a point in the map. Asking it for a
  // whole unaligned JIT span can fail even when the entry is executable.
  // Cover the maximum 32-byte prologue that detour_function may rewrite.
  const int first = kernel_get_vmem_protection(getpid(), method, 1);
  const int last = kernel_get_vmem_protection(getpid(), method + 31, 1);
  if (probe) {
    probe->first_protection = first;
    probe->last_protection = last;
  }
  if (first < 0 || last < 0) {
    if (probe)
      probe->reason = KFCHenTargetEntryReason::protection_failed;
    return false;
  }
  if (!(first & PROT_EXEC) || !(last & PROT_EXEC)) {
    if (probe)
      probe->reason = KFCHenTargetEntryReason::non_executable;
    return false;
  }
  uint8_t code[16]{};
  if (kernel_proc_copyout(getpid(), method, code, sizeof(code)) != 0) {
    if (probe)
      probe->reason = KFCHenTargetEntryReason::copyout_failed;
    return false;
  }
  const auto reason = kfchen_classify_target_entry(code);
  if (probe) {
    probe->reason = reason;
    probe->entry_valid = true;
    memcpy(probe->entry, code, sizeof(code));
  }
  // Leave the full instruction decoding to nexHEN's detour_function. An
  // uncommon but valid JIT prologue must not be treated as a firmware list.
  return reason == KFCHenTargetEntryReason::clean;
}

bool kfchen_broker_publish() {
  if (!page || !run_method || !run_detour || !update_method || !update_detour ||
      !console_method || !console_detour)
    return false;
  page->run_script_method = run_method;
  page->application_update_method = update_method;
  page->run_script_detour = run_detour;
  page->application_update_detour = update_detour;
  page->console_log_method = console_method;
  page->console_log_detour = console_detour;
  page->register_hooks = register_hooks;
  page->unregister_hooks = unregister_hooks;
  __atomic_store_n(&page->lease_state, 0, __ATOMIC_RELEASE);
  hen_log(INFO, "[KFCHen broker] RunScript, Update and ConsoleLog ready, "
                "generation 0x%lx",
          (unsigned long)generation);
  return true;
}

void kfchen_broker_run_script(
    MonoObject *executor, MonoObject *bundle,
    void (*original)(MonoObject *, MonoObject *)) {
  if (!original)
    return;
  if (!acquire_page()) {
    original(executor, bundle);
    return;
  }
  NativeRun native_original = original;
  subscribers.run(executor, bundle, call_original, &native_original);
  release_page();
}

void kfchen_broker_console_log(
    MonoString *message, int level, void *error, void *userarg,
    void (*original)(MonoString *, int, void *, void *)) {
  if (!original)
    return;
  if (!acquire_page()) {
    original(message, level, error, userarg);
    return;
  }
  NativeConsole native_original = original;
  subscribers.console_log(message, level, error, userarg,
                          call_console_original, &native_original);
  release_page();
}

bool kfchen_broker_has_update_subscribers() {
  return subscribers.has_update_subscribers();
}

void kfchen_broker_heartbeat() {
  if (!acquire_page())
    return;
  __atomic_add_fetch(&page->heartbeat, 1, __ATOMIC_RELEASE);
  release_page();
}

void kfchen_broker_after_update(MonoObject *application) {
  if (!acquire_page())
    return;
  __atomic_add_fetch(&page->heartbeat, 1, __ATOMIC_RELEASE);
  subscribers.update_after(application);
  release_page();
}

#endif
