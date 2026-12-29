/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include "kfchen_target_preflight.hpp"
#include <stdint.h>

#ifdef __PROSPERO__
#include "defs.h"

bool kfchen_broker_prepare();
void kfchen_broker_set_run_target(uint64_t method, uint64_t detour);
void kfchen_broker_set_update_target(uint64_t method, uint64_t detour);
void kfchen_broker_set_console_target(uint64_t method, uint64_t detour);
bool kfchen_broker_publish();
bool kfchen_broker_target_clean(uint64_t method,
                                KFCHenTargetProbe *probe = nullptr);
void kfchen_broker_run_script(MonoObject *executor, MonoObject *bundle,
                              void (*original)(MonoObject *, MonoObject *));
void kfchen_broker_console_log(
    MonoString *message, int level, void *error, void *userarg,
    void (*original)(MonoString *, int, void *, void *));
bool kfchen_broker_has_update_subscribers();
void kfchen_broker_heartbeat();
void kfchen_broker_after_update(MonoObject *application);
#endif
