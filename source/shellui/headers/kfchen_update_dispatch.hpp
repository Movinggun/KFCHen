/*
 * Copyright (C) 2026 KFCHen contributors.
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

// The managed receiver is rooted before the original Update, then resolved
// from the handle after it. A failed root still allows the stock Update but
// must not deliver an unsafe receiver to a subscriber.
template <typename Pin, typename Object, typename Original, typename Notify>
void KFCHenRenderAfterOriginal(Object *instance, Original original,
                               Notify notify) {
  if (!original)
    return;
  Pin pinned(instance);
  original(instance);
  if (Object *current = pinned.get())
    notify(current);
}
