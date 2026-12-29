/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#include "payload_broker_gate.hpp"
#include "payload_ini_options.hpp"

#include <cassert>
#include <string>

namespace {
int register_dummy(const KFCHenHookSubscriptionV1 *, uint64_t *) {
  return 0;
}
int unregister_dummy(uint64_t) { return 0; }

KFCHenHookBrokerV1 live_page() {
  KFCHenHookBrokerV1 page{};
  page.magic = KFCHEN_HOOK_BROKER_MAGIC;
  page.abi_version = KFCHEN_HOOK_BROKER_ABI;
  page.struct_size = sizeof(page);
  page.shellui_pid = 58;
  page.generation = 123;
  page.heartbeat = 10;
  page.run_script_method = 1;
  page.application_update_method = 2;
  page.run_script_detour = 3;
  page.application_update_detour = 4;
  page.register_hooks = register_dummy;
  page.unregister_hooks = unregister_dummy;
  page.console_log_method = 5;
  page.console_log_detour = 6;
  return page;
}
} // namespace

int main() {
  using payload_detail::format_payload_ini_entry;
  using payload_detail::parse_payload_ini_options;

  static_assert(kPayloadBrokerWaitTimeoutMs >= 45000);
  static_assert(kPayloadBrokerWaitSteps * kPayloadBrokerWaitStepMs ==
                kPayloadBrokerWaitTimeoutMs);

  const auto deferred = parse_payload_ini_options(
      "autoload&after=shellui-broker");
  assert(deferred.autoload && deferred.after_shellui_broker);
  assert(format_payload_ini_entry("Store.elf", deferred) ==
         "Store.elf?autoload&after=shellui-broker\n");
  const auto toggled_off = parse_payload_ini_options("after=shellui-broker");
  assert(!toggled_off.autoload && toggled_off.after_shellui_broker);
  assert(format_payload_ini_entry("Store.elf", toggled_off) ==
         "Store.elf?after=shellui-broker\n");
  const auto ordinary = parse_payload_ini_options("autoload");
  assert(ordinary.autoload && !ordinary.after_shellui_broker);
  assert(format_payload_ini_entry("FTP.elf", ordinary) ==
         "FTP.elf?autoload\n");
  assert(parse_payload_ini_options("AUTOLOAD=YES;AFTER=SHELLUI-BROKER")
             .after_shellui_broker);
  assert(!parse_payload_ini_options("autoload=false").autoload);

  auto before = live_page();
  auto after = before;
  ++after.heartbeat;
  assert(payload_shellui_broker_candidate(before, 58));
  assert(payload_shellui_broker_advanced(before, after, 58));
  assert(!payload_shellui_broker_advanced(before, before, 58));
  assert(!payload_shellui_broker_advanced(before, after, 59));
  ++after.generation;
  assert(!payload_shellui_broker_advanced(before, after, 58));
  after = before;
  after.lease_state |= KFCHEN_HOOK_BROKER_CLOSING;
  assert(!payload_shellui_broker_candidate(after, 58));
  after = before;
  after.console_log_detour = 0;
  assert(!payload_shellui_broker_candidate(after, 58));
  after = before;
  ++after.abi_version;
  assert(!payload_shellui_broker_candidate(after, 58));
  return 0;
}
