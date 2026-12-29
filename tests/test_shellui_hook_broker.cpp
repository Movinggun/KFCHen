/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "kfchen_hook_broker.h"
#include "kfchen_broker_lifecycle.hpp"
#include "kfchen_hook_dispatch.hpp"
#include "kfchen_target_preflight.hpp"
#include "kfchen_update_dispatch.hpp"

#include <atomic>
#include <cassert>
#include <cstring>
#include <thread>

namespace {
std::atomic<int> original_calls{0};
std::atomic<int> console_original_calls{0};
int order[5]{};
unsigned order_index = 0;
int console_order[4]{};
unsigned console_order_index = 0;
bool rooted = false, root_fails = false;
int frame_stage = 0;

struct FakeObject {};
struct FakePin {
  FakeObject *value;
  explicit FakePin(FakeObject *object) : value(root_fails ? nullptr : object) {
    rooted = value != nullptr;
  }
  ~FakePin() { rooted = false; }
  FakeObject *get() { return value; }
};
void fake_update(FakeObject *) {
  assert(frame_stage == 0);
  assert(rooted == !root_fails);
  frame_stage = 1;
}
void after_update(FakeObject *) {
  assert(rooted && frame_stage == 1);
  frame_stage = 2;
}

void original(void *, void *, void *) { ++original_calls; }
void console_original(void *, void *, int, void *, void *) {
  ++console_original_calls;
}
int console_unhandled(void *, void *, int, void *, void *,
                      KFCHenConsoleNextV2, void *) {
  return 0;
}
int console_consumed(void *, void *, int, void *, void *,
                     KFCHenConsoleNextV2, void *) {
  return 1;
}
int console_double_next(void *, void *message, int level, void *error,
                        void *userarg, KFCHenConsoleNextV2 next,
                        void *context) {
  next(context, message, level, error, userarg);
  next(context, message, level, error, userarg);
  return 0;
}
void console_ordered_original(void *, void *, int, void *, void *) {
  console_order[console_order_index++] = 3;
}
int console_around_a(void *, void *message, int level, void *error,
                     void *userarg, KFCHenConsoleNextV2 next,
                     void *context) {
  console_order[console_order_index++] = 1;
  next(context, message, level, error, userarg);
  console_order[console_order_index++] = 4;
  return 0;
}
int console_around_b(void *, void *, int, void *, void *,
                     KFCHenConsoleNextV2, void *) {
  console_order[console_order_index++] = 2;
  return 0; // The broker auto-forwards to the terminal handler.
}
int console_owned_marker(void *, void *message, int level, void *error,
                         void *userarg, KFCHenConsoleNextV2 next,
                         void *context) {
  if (message && std::strcmp(static_cast<const char *>(message),
                             "kfc-owned") == 0)
    return 1;
  next(context, message, level, error, userarg);
  return 0;
}

void double_next(void *, void *executor, void *bundle, KFCHenRunNextV1 next,
                 void *context) {
  next(context, executor, bundle);
  next(context, executor, bundle);
}

void omit_next(void *, void *, void *, KFCHenRunNextV1, void *) {}

void ordered_original(void *, void *, void *) { order[order_index++] = 3; }
void around_a(void *, void *executor, void *bundle, KFCHenRunNextV1 next,
              void *context) {
  order[order_index++] = 1;
  next(context, executor, bundle);
  order[order_index++] = 5;
}
void around_b(void *, void *executor, void *bundle, KFCHenRunNextV1 next,
              void *context) {
  order[order_index++] = 2;
  next(context, executor, bundle);
  order[order_index++] = 4;
}

struct Blocker {
  std::atomic<bool> entered{false};
  std::atomic<bool> release{false};
};

int blocking_console(void *user, void *message, int level, void *error,
                     void *userarg, KFCHenConsoleNextV2 next,
                     void *context) {
  auto *blocker = static_cast<Blocker *>(user);
  blocker->entered = true;
  while (!blocker->release)
    std::this_thread::yield();
  next(context, message, level, error, userarg);
  return 0;
}

void blocking_update(void *user, void *) {
  auto *blocker = static_cast<Blocker *>(user);
  blocker->entered = true;
  while (!blocker->release)
    std::this_thread::yield();
}

void wait_true(const std::atomic<bool> &flag) {
  for (unsigned i = 0; i < 1000000 && !flag; ++i)
    std::this_thread::yield();
  assert(flag);
}
} // namespace

int main() {
  uint8_t entry[16]{0x55, 0x48, 0x89, 0xe5};
  assert(kfchen_classify_target_entry(entry) == KFCHenTargetEntryReason::clean);
  entry[0] = 0xe9;
  assert(kfchen_classify_target_entry(entry) ==
         KFCHenTargetEntryReason::jump_relative);
  entry[0] = 0xcc;
  assert(kfchen_classify_target_entry(entry) ==
         KFCHenTargetEntryReason::breakpoint);
  entry[0] = 0x0f;
  entry[1] = 0x0b;
  assert(kfchen_classify_target_entry(entry) ==
         KFCHenTargetEntryReason::invalid_instruction);
  KFCHenTargetProbe probe{};
  probe.entry_valid = true;
  std::memcpy(probe.entry, entry, sizeof(entry));
  char formatted[33]{};
  kfchen_format_target_entry(probe, formatted);
  assert(std::strlen(formatted) == 32);
  probe.entry_valid = false;
  kfchen_format_target_entry(probe, formatted);
  assert(std::strcmp(formatted, "unavailable") == 0);

  assert(kfchen_target_probe_retryable(
      KFCHenTargetEntryReason::protection_failed));
  assert(kfchen_target_probe_retryable(
      KFCHenTargetEntryReason::copyout_failed));
  assert(!kfchen_target_probe_retryable(
      KFCHenTargetEntryReason::jump_indirect));
  assert(!kfchen_target_probe_retryable(
      KFCHenTargetEntryReason::non_executable));

  int resolved = 0, checked = 0, waited = 0;
  uint64_t method = 0;
  unsigned attempts = 0;
  auto resolve = [&] { return uint64_t(0x1000 + ++resolved); };
  auto wait = [&] { ++waited; };
  auto transient_then_clean = [&](uint64_t candidate,
                                  KFCHenTargetProbe *result) {
    assert(candidate == uint64_t(0x1000 + resolved));
    result->reason = ++checked < 3
                         ? KFCHenTargetEntryReason::protection_failed
                         : KFCHenTargetEntryReason::clean;
    return result->reason == KFCHenTargetEntryReason::clean;
  };
  assert(kfchen_probe_target_bounded(resolve, transient_then_clean, wait, 5,
                                     &method, &probe, &attempts));
  assert(resolved == 3 && checked == 3 && waited == 2 && attempts == 3);
  assert(method == 0x1003 && probe.reason == KFCHenTargetEntryReason::clean);

  resolved = checked = waited = 0;
  auto occupied = [&](uint64_t, KFCHenTargetProbe *result) {
    ++checked;
    result->reason = KFCHenTargetEntryReason::jump_relative;
    return false;
  };
  assert(!kfchen_probe_target_bounded(resolve, occupied, wait, 5, &method,
                                      &probe, &attempts));
  assert(resolved == 1 && checked == 1 && waited == 0 && attempts == 1);
  assert(probe.reason == KFCHenTargetEntryReason::jump_relative);

  resolved = checked = waited = 0;
  auto unavailable = [&](uint64_t, KFCHenTargetProbe *result) {
    ++checked;
    result->reason = KFCHenTargetEntryReason::copyout_failed;
    return false;
  };
  assert(!kfchen_probe_target_bounded(resolve, unavailable, wait, 3, &method,
                                      &probe, &attempts));
  assert(resolved == 3 && checked == 3 && waited == 2 && attempts == 3);
  assert(probe.reason == KFCHenTargetEntryReason::copyout_failed);

  KFCHenHookDispatch dispatch;
  KFCHenHookSubscriptionV1 hook{};
  hook.abi_version = KFCHEN_HOOK_BROKER_ABI;
  hook.struct_size = sizeof(hook);
  uint64_t token = 0;

  dispatch.run(nullptr, nullptr, original, nullptr);
  assert(original_calls == 1);

  hook.around_run_script = double_next;
  assert(dispatch.add(&hook, 77, &token) == 0);
  dispatch.run(nullptr, nullptr, original, nullptr);
  assert(original_calls == 2);
  assert(dispatch.remove(token) == 0);

  hook.around_run_script = omit_next;
  assert(dispatch.add(&hook, 77, &token) == 0);
  dispatch.run(nullptr, nullptr, original, nullptr);
  assert(original_calls == 3);
  assert(dispatch.remove(token) == 0);

  uint64_t token_a = 0, token_b = 0;
  hook.around_run_script = around_a;
  assert(dispatch.add(&hook, 77, &token_a) == 0);
  hook.around_run_script = around_b;
  assert(dispatch.add(&hook, 77, &token_b) == 0);
  dispatch.run(nullptr, nullptr, ordered_original, nullptr);
  assert(order_index == 5);
  for (unsigned i = 0; i < 5; ++i)
    assert(order[i] == (int)i + 1);
  assert(dispatch.remove(token_a) == 0);
  assert(dispatch.remove(token_b) == 0);
  assert(dispatch.remove(token_a) == -1);

  dispatch.console_log(nullptr, 0, nullptr, nullptr, console_original,
                       nullptr);
  assert(console_original_calls == 1);
  hook.around_run_script = nullptr;
  hook.around_console_log = console_unhandled;
  assert(dispatch.add(&hook, 77, &token) == 0);
  dispatch.console_log(nullptr, 0, nullptr, nullptr, console_original,
                       nullptr);
  assert(console_original_calls == 2);
  assert(dispatch.remove(token) == 0);
  hook.around_console_log = console_consumed;
  assert(dispatch.add(&hook, 77, &token) == 0);
  dispatch.console_log(nullptr, 0, nullptr, nullptr, console_original,
                       nullptr);
  assert(console_original_calls == 2);
  assert(dispatch.remove(token) == 0);
  hook.around_console_log = console_double_next;
  assert(dispatch.add(&hook, 77, &token) == 0);
  dispatch.console_log(nullptr, 0, nullptr, nullptr, console_original,
                       nullptr);
  assert(console_original_calls == 3);
  assert(dispatch.remove(token) == 0);
  hook.around_console_log = console_around_a;
  assert(dispatch.add(&hook, 77, &token_a) == 0);
  hook.around_console_log = console_around_b;
  assert(dispatch.add(&hook, 77, &token_b) == 0);
  dispatch.console_log(nullptr, 0, nullptr, nullptr,
                       console_ordered_original, nullptr);
  assert(console_order_index == 4);
  for (unsigned i = 0; i < 4; ++i)
    assert(console_order[i] == (int)i + 1);
  assert(dispatch.remove(token_a) == 0);
  assert(dispatch.remove(token_b) == 0);
  hook.around_console_log = console_owned_marker;
  assert(dispatch.add(&hook, 77, &token) == 0);
  dispatch.console_log((void *)"nexhen-folder-sync", 0, nullptr, nullptr,
                       console_original, nullptr);
  assert(console_original_calls == 4);
  dispatch.console_log((void *)"kfc-owned", 0, nullptr, nullptr,
                       console_original, nullptr);
  assert(console_original_calls == 4);
  assert(dispatch.remove(token) == 0);

  Blocker console_blocker;
  hook.around_console_log = blocking_console;
  hook.user = &console_blocker;
  assert(dispatch.add(&hook, 77, &token) == 0);
  std::thread console([&] {
    dispatch.console_log(nullptr, 0, nullptr, nullptr, console_original,
                         nullptr);
  });
  wait_true(console_blocker.entered);
  std::atomic<bool> console_remove_done{false};
  std::thread console_remove([&] {
    assert(dispatch.remove(token) == 0);
    console_remove_done = true;
  });
  for (unsigned i = 0; i < 1000; ++i)
    std::this_thread::yield();
  assert(!console_remove_done);
  console_blocker.release = true;
  console.join();
  console_remove.join();
  assert(console_remove_done && console_original_calls == 5);
  hook.around_console_log = nullptr;
  hook.user = nullptr;

  uint64_t limits[KFCHEN_HOOK_BROKER_MAX_SUBSCRIBERS]{};
  hook.around_run_script = omit_next;
  for (auto &limit : limits)
    assert(dispatch.add(&hook, 77, &limit) == 0);
  uint64_t rejected = 0;
  assert(dispatch.add(&hook, 77, &rejected) == -2);
  for (auto limit : limits)
    assert(dispatch.remove(limit) == 0);

  Blocker blocker;
  assert(!dispatch.has_update_subscribers());
  hook.around_run_script = nullptr;
  hook.after_application_update = blocking_update;
  hook.user = &blocker;
  assert(dispatch.add(&hook, 77, &token) == 0);
  assert(dispatch.has_update_subscribers());
  std::thread update([&] { dispatch.update_after(nullptr); });
  wait_true(blocker.entered);
  std::atomic<bool> remove_started{false};
  std::atomic<bool> unregistered{false};
  std::thread remove([&] {
    remove_started = true;
    assert(dispatch.remove(token) == 0);
    unregistered = true;
  });
  wait_true(remove_started);
  // The registration cannot be removed while its callback is in flight.
  for (unsigned i = 0; i < 1000; ++i)
    std::this_thread::yield();
  assert(!unregistered);
  blocker.release = true;
  update.join();
  remove.join();
  assert(unregistered);
  assert(!dispatch.has_update_subscribers());

  FakeObject application;
  KFCHenRenderAfterOriginal<FakePin>(&application, fake_update, after_update);
  assert(frame_stage == 2 && !rooted);
  root_fails = true;
  frame_stage = 0;
  KFCHenRenderAfterOriginal<FakePin>(&application, fake_update, after_update);
  assert(frame_stage == 1 && !rooted);

  KFCHenHookBrokerV1 page{};
  assert(KFCHenBrokerPriorPage(&page, 58) ==
         KFCHenPriorPage::stale_or_empty);
  page.shellui_pid = 58;
  page.magic = KFCHEN_HOOK_BROKER_MAGIC;
  page.abi_version = 1;
  page.struct_size = sizeof(page);
  assert(KFCHenBrokerPriorPage(&page, 58) ==
         KFCHenPriorPage::unsupported_live);
  page.abi_version = KFCHEN_HOOK_BROKER_ABI + 1;
  page.struct_size = sizeof(page);
  assert(KFCHenBrokerPriorPage(&page, 58) ==
         KFCHenPriorPage::unsupported_live);
  page.abi_version = KFCHEN_HOOK_BROKER_ABI;
  page.struct_size = sizeof(page) + 8;
  assert(KFCHenBrokerPriorPage(&page, 58) ==
         KFCHenPriorPage::unsupported_live);
  page.struct_size = sizeof(page);
  assert(KFCHenBrokerPriorPage(&page, 58) ==
         KFCHenPriorPage::compatible);
  assert(KFCHenBrokerPriorPage(&page, 59) ==
         KFCHenPriorPage::stale_or_empty);
  page.generation = 123;
  assert(!KFCHenBrokerTryLease(&page, 122));
  assert(KFCHenBrokerTryLease(&page, 123));
  assert((page.lease_state & KFCHEN_HOOK_BROKER_LEASE_MASK) == 1);
  __atomic_fetch_or(&page.lease_state, KFCHEN_HOOK_BROKER_CLOSING,
                    __ATOMIC_ACQ_REL);
  assert(!KFCHenBrokerTryLease(&page, 123));
  KFCHenBrokerReleaseLease(&page);
  assert((page.lease_state & KFCHEN_HOOK_BROKER_LEASE_MASK) == 0);
  page.generation = 124;
  assert(!KFCHenBrokerTryLease(&page, 123));
  page.lease_state = 0;
  assert(KFCHenBrokerTryLease(&page, 124));
  KFCHenBrokerReleaseLease(&page);

  // A callback registration and a hot reload cannot both win the same
  // generation. If registration wins, the old image remains mapped.
  for (unsigned attempt = 0; attempt < 100; ++attempt) {
    KFCHenHookBrokerV1 racing{};
    racing.generation = 901;
    std::atomic<bool> go{false}, registered{false}, replaced{false};
    std::thread registration([&] {
      while (!go)
        std::this_thread::yield();
      assert(KFCHenBrokerLockControl(&racing));
      if (!(racing.lease_state & KFCHEN_HOOK_BROKER_CLOSING)) {
        racing.reserved[0] = 1;
        registered = true;
      }
      KFCHenBrokerUnlockControl(&racing);
    });
    std::thread reload([&] {
      while (!go)
        std::this_thread::yield();
      assert(KFCHenBrokerLockControl(&racing));
      replaced = KFCHenBrokerAdmitReplacement(&racing);
      KFCHenBrokerUnlockControl(&racing);
    });
    go = true;
    registration.join();
    reload.join();
    assert(registered != replaced);
    if (registered) {
      assert(racing.reserved[0] == 1);
      assert(!(racing.lease_state & KFCHEN_HOOK_BROKER_CLOSING));
      assert(KFCHenBrokerTryLease(&racing, 901));
      KFCHenBrokerReleaseLease(&racing);
    } else {
      assert(racing.lease_state & KFCHEN_HOOK_BROKER_CLOSING);
      assert(!KFCHenBrokerTryLease(&racing, 901));
    }
  }
}
