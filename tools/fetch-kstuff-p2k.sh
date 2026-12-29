#!/usr/bin/env bash
# Copyright (C) 2026 KFCHen contributors
# SPDX-License-Identifier: GPL-3.0-or-later

set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# shellcheck source=kstuff-p2k.lock
source "$ROOT/tools/kstuff-p2k.lock"

if [ "$#" -ne 1 ]; then
    printf 'Usage: %s destination.elf\n' "$0" >&2
    exit 2
fi

destination="$1"
verify() {
    printf '%s  %s\n' "$KSTUFF_NG_SHA256" "$1" | sha256sum --check --status
}

if [ -s "$destination" ] && verify "$destination"; then
    printf 'Verified %s %s (%s)\n' "$KSTUFF_NG_REPO" "$KSTUFF_NG_TAG" "$destination"
    exit 0
fi

mkdir -p "$(dirname "$destination")"
partial="${destination}.part.$$"
trap 'rm -f "$partial"' EXIT
url="${KFCHEN_KSTUFF_RELEASE_URL:-https://github.com/$KSTUFF_NG_REPO/releases/download/$KSTUFF_NG_TAG/$KSTUFF_NG_ASSET}"
curl -fL --connect-timeout 20 --max-time 600 --retry 3 -o "$partial" "$url"

if [ ! -s "$partial" ] || ! verify "$partial"; then
    printf 'Refusing %s: SHA-256 does not match tools/kstuff-p2k.lock\n' "$url" >&2
    exit 1
fi

mv -f "$partial" "$destination"
printf 'Installed %s %s (%s)\n' "$KSTUFF_NG_REPO" "$KSTUFF_NG_TAG" "$destination"
