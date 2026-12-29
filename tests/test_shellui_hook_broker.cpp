/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "kfchen_hook_broker.h"
#include "kfchen_broker_lifecycle.hpp"
#include "kfchen_hook_dispatch.hpp"
#include "kfchen_update_dispatch.hpp"

#include <atomic>
#include <cassert>
#include <thread>

namespace {
std::atomic<int> original_calls{0};
int order[5]{};
unsigned order_index = 0;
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
