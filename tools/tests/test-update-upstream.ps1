# Copyright (C) 2026 KFCHen contributors
# SPDX-License-Identifier: GPL-3.0-or-later

$ErrorActionPreference = 'Stop'
$updater = (Resolve-Path (Join-Path $PSScriptRoot '..\update-upstream.ps1')).Path
$temporaryRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
$testRoot = Join-Path $temporaryRoot ('kfchen-sync-' + [guid]::NewGuid().ToString('N'))
$upstreamBare = Join-Path $testRoot 'ItsJokerZz\nexHEN.git'
$forkBare = Join-Path $testRoot 'Movinggun\KFCHen.git'
$source = Join-Path $testRoot 'source'
$work = Join-Path $testRoot 'work'

function Git-Run {
    param([string] $At, [string[]] $Arguments)
    & git -C $At @Arguments | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "git $($Arguments -join ' ') failed" }
}

function Updater-Run {
    param([switch] $ExpectFailure)
    & pwsh -NoProfile -File $updater -RepositoryPath $work -Push | Out-Null
    $failed = $LASTEXITCODE -ne 0
    if ($failed -ne [bool]$ExpectFailure) {
        throw "Updater failure state $failed did not match expected $ExpectFailure"
    }
}

try {
    New-Item -ItemType Directory -Path (Split-Path $upstreamBare) -Force | Out-Null
    & git init --bare --initial-branch=release $upstreamBare | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'Bare upstream init failed' }
    & git clone --quiet $upstreamBare $source
    if ($LASTEXITCODE -ne 0) { throw 'Upstream working clone failed' }
    Git-Run $source @('config', 'user.name', 'KFCHen sync test')
    Git-Run $source @('config', 'user.email', 'kfchen-sync@example.invalid')
    Set-Content -LiteralPath (Join-Path $source 'README.md') -Value 'Upstream initial' -NoNewline
    Git-Run $source @('add', 'README.md')
    Git-Run $source @('commit', '-m', 'Upstream initial')
    Git-Run $source @('push', 'origin', 'release')
    New-Item -ItemType Directory -Path (Split-Path $forkBare) -Force | Out-Null
    & git clone --quiet --bare $upstreamBare $forkBare
    if ($LASTEXITCODE -ne 0) { throw 'Fork bare clone failed' }
    & git clone --quiet $forkBare $work
    if ($LASTEXITCODE -ne 0) { throw 'Fork working clone failed' }
    Git-Run $work @('config', 'user.name', 'KFCHen sync test')
    Git-Run $work @('config', 'user.email', 'kfchen-sync@example.invalid')
    Git-Run $work @('switch', '-c', 'kfchen')
    Set-Content -LiteralPath (Join-Path $work 'kfc.txt') -Value 'Fork change' -NoNewline
    Git-Run $work @('add', 'kfc.txt')
    Git-Run $work @('commit', '-m', 'Fork change')
    $initialHead = (& git -C $work rev-parse HEAD).Trim()

    # A fixture remote with the official repository path suffix avoids network access.
    $upstreamUrl = 'file:///' + ($upstreamBare -replace '\\', '/')
    Git-Run $work @('remote', 'add', 'upstream', $upstreamUrl)
    Git-Run $work @('fetch', 'upstream', 'release')
    Updater-Run
    $firstHead = (& git -C $work rev-parse HEAD).Trim()
    if ($firstHead -ne $initialHead) { throw 'No-op update changed HEAD' }

    Set-Content -LiteralPath (Join-Path $source 'UPSTREAM.md') -Value 'New release' -NoNewline
    Git-Run $source @('add', 'UPSTREAM.md')
    Git-Run $source @('commit', '-m', 'Upstream new release')
    Git-Run $source @('push', 'origin', 'release')
    Updater-Run
    $mergedHead = (& git -C $work rev-parse HEAD).Trim()
    if ($mergedHead -eq $firstHead -or
        -not (Test-Path -LiteralPath (Join-Path $work 'UPSTREAM.md')) -or
        -not (Test-Path -LiteralPath (Join-Path $work 'kfc.txt'))) {
        throw 'Upstream merge did not preserve both histories'
    }
    $forkHead = (& git --git-dir=$forkBare rev-parse refs/heads/kfchen).Trim()
    if ($forkHead -ne $mergedHead) { throw 'Fork push did not advance' }
    Updater-Run
    if ((& git -C $work rev-parse HEAD).Trim() -ne $mergedHead) {
        throw 'Repeated update changed HEAD'
    }

    Set-Content -LiteralPath (Join-Path $work 'dirty.tmp') -Value 'dirty'
    Updater-Run -ExpectFailure
    if ((& git -C $work rev-parse HEAD).Trim() -ne $mergedHead) {
        throw 'Dirty-tree refusal changed HEAD'
    }
    Remove-Item -LiteralPath (Join-Path $work 'dirty.tmp')
    Git-Run $work @('remote', 'set-url', 'origin', $upstreamUrl)
    Updater-Run -ExpectFailure
    if ((& git --git-dir=$upstreamBare show-ref --verify refs/heads/kfchen 2>$null) -ne $null) {
        throw 'Updater pushed KFCHen branch to upstream'
    }
    Write-Host 'KFCHen updater: merge, push, repeat, dirty and wrong-origin refusal passed'
} finally {
    $resolved = [IO.Path]::GetFullPath($testRoot)
    if (-not $resolved.StartsWith($temporaryRoot, [StringComparison]::OrdinalIgnoreCase) -or
        -not (Split-Path $resolved -Leaf).StartsWith('kfchen-sync-')) {
        throw "Refusing to remove unexpected test directory: $resolved"
    }
    if (Test-Path -LiteralPath $resolved) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
