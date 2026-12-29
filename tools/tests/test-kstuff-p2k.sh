#!/usr/bin/env bash
# Copyright (C) 2026 KFCHen contributors
# SPDX-License-Identifier: GPL-3.0-or-later

set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
temp="$(mktemp -d)"
trap 'rm -f "$temp/fake.elf" "$temp/output.elf"; rmdir "$temp"' EXIT

printf 'not the pinned kstuff binary\n' > "$temp/fake.elf"
if KFCHEN_KSTUFF_RELEASE_URL="file://$temp/fake.elf" \
    bash "$ROOT/tools/fetch-kstuff-p2k.sh" "$temp/output.elf" > /dev/null 2>&1; then
    echo 'A wrong SHA-256 was accepted' >&2
    exit 1
fi
if [ -e "$temp/output.elf" ]; then
    echo 'The wrong binary reached the destination' >&2
    exit 1
fi
echo 'Wrong kstuff SHA-256 rejected'
