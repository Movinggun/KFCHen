/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "kfchen_hook_broker.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <unistd.h>

class KFCHenHookDispatch {
public:
  using OriginalRun = void (*)(void *context, void *executor, void *bundle);
  using OriginalConsole = void (*)(void *context, void *message, int level,
                                   void *error, void *userarg);

  int add(const KFCHenHookSubscriptionV1 *hooks, std::uint64_t generation,
          std::uint64_t *token) {
    if (!hooks || !token ||
        hooks->abi_version != KFCHEN_HOOK_BROKER_ABI ||
        hooks->struct_size != sizeof(*hooks) ||
        (!hooks->around_run_script && !hooks->after_application_update &&
         !hooks->around_console_log))
      return -1;

    std::lock_guard<std::mutex> guard(lock_);
    for (Slot &slot : slots_) {
      if (slot.enabled || slot.active)
        continue;
      slot.hooks = *hooks;
      slot.token = (generation ^ (++serial_ << 1)) | 1;
      if (!slot.token)
        slot.token = 1;
      slot.enabled = true;
      if (slot.hooks.after_application_update)
        ++update_count_;
      *token = slot.token;
      return 0;
    }
    return -2;
  }

  // A client must not call this from one of its own callbacks. If a callback
  // has stalled, the owner must keep its image mapped and retry unregister.
  int remove(std::uint64_t token) {
    if (!token)
      return -1;
    for (unsigned attempt = 0; attempt < 2000; ++attempt) {
      bool found = false;
      {
        std::lock_guard<std::mutex> guard(lock_);
        for (Slot &slot : slots_) {
          if (slot.token != token)
            continue;
          found = true;
          if (slot.enabled && slot.hooks.after_application_update)
            --update_count_;
          slot.enabled = false;
          if (!slot.active) {
            slot = {};
            return 0;
          }
          break;
        }
      }
      if (!found)
        return -1;
      usleep(1000);
    }
    return -2;
  }

  void run(void *executor, void *bundle, OriginalRun original,
           void *original_context) {
    if (!original)
      return;
    RunState state{};
    state.original = original;
    state.original_context = original_context;
    {
      std::lock_guard<std::mutex> guard(lock_);
      for (unsigned i = 0; i < slots_.size(); ++i) {
        Slot &slot = slots_[i];
        if (!slot.enabled || !slot.hooks.around_run_script)
          continue;
        ++slot.active;
        state.callbacks[state.count++] = {i, slot.hooks};
      }
    }
    run_next(&state, 0, executor, bundle);
    release(state.callbacks, state.count);
  }

  void update_after(void *application) {
    std::array<Snapshot, KFCHEN_HOOK_BROKER_MAX_SUBSCRIBERS> callbacks{};
    unsigned count = 0;
    {
      std::lock_guard<std::mutex> guard(lock_);
      for (unsigned i = 0; i < slots_.size(); ++i) {
        Slot &slot = slots_[i];
        if (!slot.enabled || !slot.hooks.after_application_update)
          continue;
        ++slot.active;
        callbacks[count++] = {i, slot.hooks};
      }
    }
    for (unsigned i = 0; i < count; ++i)
      callbacks[i].hooks.after_application_update(callbacks[i].hooks.user,
                                                  application);
    release(callbacks, count);
  }

  void console_log(void *message, int level, void *error, void *userarg,
                   OriginalConsole original, void *original_context) {
    if (!original)
      return;
    ConsoleState state{};
    state.original = original;
    state.original_context = original_context;
    {
      std::lock_guard<std::mutex> guard(lock_);
      for (unsigned i = 0; i < slots_.size(); ++i) {
        Slot &slot = slots_[i];
        if (!slot.enabled || !slot.hooks.around_console_log)
          continue;
        ++slot.active;
        state.callbacks[state.count++] = {i, slot.hooks};
      }
    }
    console_next(&state, 0, message, level, error, userarg);
    release(state.callbacks, state.count);
  }

  bool has_update_subscribers() const {
    return update_count_.load(std::memory_order_acquire) != 0;
  }

private:
  struct Slot {
    KFCHenHookSubscriptionV1 hooks{};
    std::uint64_t token = 0;
    unsigned active = 0;
    bool enabled = false;
  };
  struct Snapshot {
    unsigned slot = 0;
    KFCHenHookSubscriptionV1 hooks{};
  };
  struct RunState {
    OriginalRun original = nullptr;
    void *original_context = nullptr;
    std::array<Snapshot, KFCHEN_HOOK_BROKER_MAX_SUBSCRIBERS> callbacks{};
    unsigned count = 0;
  };
  struct NextState {
    RunState *run = nullptr;
    unsigned index = 0;
    bool called = false;
  };
  struct ConsoleState {
    OriginalConsole original = nullptr;
    void *original_context = nullptr;
    std::array<Snapshot, KFCHEN_HOOK_BROKER_MAX_SUBSCRIBERS> callbacks{};
    unsigned count = 0;
  };
  struct ConsoleNextState {
    ConsoleState *dispatch = nullptr;
    unsigned index = 0;
    bool called = false;
  };

  static void call_next(void *context, void *executor, void *bundle) {
    auto *next = static_cast<NextState *>(context);
    if (!next || next->called)
      return;
    next->called = true;
    run_next(next->run, next->index, executor, bundle);
  }

  static void run_next(RunState *state, unsigned index, void *executor,
                       void *bundle) {
    if (index >= state->count) {
      state->original(state->original_context, executor, bundle);
      return;
    }
    const Snapshot &snapshot = state->callbacks[index];
    NextState next{state, index + 1, false};
    snapshot.hooks.around_run_script(snapshot.hooks.user, executor, bundle,
                                     call_next, &next);
    if (!next.called)
      call_next(&next, executor, bundle);
  }

  static void call_console_next(void *context, void *message, int level,
                                void *error, void *userarg) {
    auto *next = static_cast<ConsoleNextState *>(context);
    if (!next || next->called)
      return;
    next->called = true;
    console_next(next->dispatch, next->index, message, level, error, userarg);
  }

  static void console_next(ConsoleState *state, unsigned index,
                           void *message, int level, void *error,
                           void *userarg) {
    if (index >= state->count) {
      state->original(state->original_context, message, level, error, userarg);
      return;
    }
    const Snapshot &snapshot = state->callbacks[index];
    ConsoleNextState next{state, index + 1, false};
    const int consumed = snapshot.hooks.around_console_log(
        snapshot.hooks.user, message, level, error, userarg,
        call_console_next, &next);
    if (!next.called && !consumed)
      call_console_next(&next, message, level, error, userarg);
  }

  void release(const std::array<Snapshot, KFCHEN_HOOK_BROKER_MAX_SUBSCRIBERS>
                   &callbacks,
               unsigned count) {
    std::lock_guard<std::mutex> guard(lock_);
    for (unsigned i = 0; i < count; ++i)
      --slots_[callbacks[i].slot].active;
  }

  std::mutex lock_;
  std::array<Slot, KFCHEN_HOOK_BROKER_MAX_SUBSCRIBERS> slots_{};
  std::atomic<unsigned> update_count_{0};
  std::uint64_t serial_ = 0;
};
