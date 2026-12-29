# Copyright (C) 2026 KFCHen contributors
# SPDX-License-Identifier: GPL-3.0-or-later

<#
.SYNOPSIS
Merges the latest nexHEN release into the KFCHen branch.

.EXAMPLE
pwsh ./tools/update-upstream.ps1

.EXAMPLE
pwsh ./tools/update-upstream.ps1 -Push
#>
[CmdletBinding()]
param(
    [string] $RepositoryPath = (Join-Path $PSScriptRoot '..'),
    [string] $UpstreamRemote = 'upstream',
    [string] $UpstreamBranch = 'release',
    [string] $ForkBranch = 'kfchen',
    [switch] $Push
)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path -LiteralPath $RepositoryPath).Path

function Git-Text {
    param([string[]] $Arguments)
    $output = & git -C $repo @Arguments 2>&1
    if ($LASTEXITCODE -ne 0) {
        throw "git $($Arguments -join ' ') failed ($LASTEXITCODE): $($output -join ' ')"
    }
    return (($output | ForEach-Object { "$_" }) -join "`n").Trim()
}

function Git-Run {
    param([string[]] $Arguments)
    & git -C $repo @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "git $($Arguments -join ' ') failed ($LASTEXITCODE)"
    }
}

function Git-TryText {
    param([string[]] $Arguments)
    $output = & git -C $repo @Arguments 2>$null
    if ($LASTEXITCODE -ne 0) { return '' }
    return (($output | ForEach-Object { "$_" }) -join "`n").Trim()
}

function Git-IsAncestor {
    param([string] $Ancestor, [string] $Descendant)
    & git -C $repo merge-base --is-ancestor $Ancestor $Descendant 2>$null
    return $LASTEXITCODE -eq 0
}

if ((Git-Text @('rev-parse', '--is-inside-work-tree')) -ne 'true') {
    throw "Not a Git worktree: $repo"
}
if ((Git-Text @('symbolic-ref', '--short', 'HEAD')) -ne $ForkBranch) {
    throw "Switch to the $ForkBranch branch before updating."
}
if (Git-Text @('status', '--porcelain=v1', '--untracked-files=normal')) {
    throw 'Commit or remove local changes before updating. Nothing was fetched or merged.'
}

$remoteNames = @((Git-Text @('remote')) -split "`n")
if ($UpstreamRemote -notin $remoteNames) {
    if ($UpstreamRemote -ne 'upstream') {
        throw "Remote $UpstreamRemote is missing; add it manually before updating."
    }
    Write-Host 'Adding the original nexHEN repository as upstream...'
    Git-Run @('remote', 'add', 'upstream', 'https://github.com/ItsJokerZz/nexHEN.git')
}
$upstreamUrl = Git-Text @('remote', 'get-url', $UpstreamRemote)
if (($upstreamUrl -replace '\\', '/') -notmatch '(^|[/:])ItsJokerZz/nexHEN(\.git)?$') {
    throw "The $UpstreamRemote remote does not point to ItsJokerZz/nexHEN: $upstreamUrl"
}
$oldHead = Git-Text @('rev-parse', 'HEAD')
$upstreamRef = "refs/remotes/$UpstreamRemote/$UpstreamBranch"
$oldUpstream = Git-TryText @('rev-parse', '--verify', $upstreamRef)

$remoteForkHead = ''
if ($Push) {
    $forkUrl = Git-Text @('remote', 'get-url', 'origin')
    if (($forkUrl -replace '\\', '/') -notmatch '(^|[/:])Movinggun/KFCHen(\.git)?$') {
        throw "origin must point to the Movinggun/KFCHen fork before pushing: $forkUrl"
    }
    $remoteLine = Git-Text @('ls-remote', '--heads', 'origin', $ForkBranch)
    if ($remoteLine) {
        $remoteForkHead = ($remoteLine -split '\s+')[0]
        if (-not (Git-IsAncestor $remoteForkHead $oldHead)) {
            throw "origin/$ForkBranch has commits absent from this checkout. Fetch/review them before updating."
        }
    }
}

Write-Host "Fetching $UpstreamRemote/$UpstreamBranch..."
Git-Run @('fetch', '--no-tags', $UpstreamRemote, $UpstreamBranch)
$newUpstream = Git-Text @('rev-parse', '--verify', $upstreamRef)
if ($oldUpstream -and -not (Git-IsAncestor $oldUpstream $newUpstream)) {
    throw "Upstream $UpstreamBranch moved backward or was rewritten. Review it manually; no rebase was started."
}

if (-not (Git-IsAncestor $newUpstream $oldHead)) {
    Write-Host "Merging $newUpstream into KFCHen without rewriting published history..."
    try {
        Git-Run @('merge', '--no-ff', '--no-edit', "$UpstreamRemote/$UpstreamBranch")
    } catch {
        Write-Error "Merge stopped. Resolve conflicts and commit the merge, or run 'git merge --abort'. The script will not force a resolution or push." -ErrorAction Continue
        throw
    }
} else {
    Write-Host 'Already based on the latest upstream release.'
}

if (-not (Git-IsAncestor $newUpstream 'HEAD')) {
    throw 'The updated branch does not contain the fetched upstream release.'
}
Git-Run @('diff', '--check', "$UpstreamRemote/$UpstreamBranch...HEAD")

if ($Push) {
    if (Git-Text @('status', '--porcelain=v1', '--untracked-files=normal')) {
        throw 'Working tree changed during update; refusing to push.'
    }
    if ($remoteForkHead) {
        Git-Run @('push', 'origin', "HEAD:refs/heads/$ForkBranch")
    } else {
        Git-Run @('push', '--set-upstream', 'origin', "HEAD:refs/heads/$ForkBranch")
    }
}

$newHead = Git-Text @('rev-parse', 'HEAD')
Write-Host "KFCHen: $oldHead -> $newHead"
Write-Host "Upstream: $oldUpstream -> $newUpstream"
Write-Host 'The PS5 build runs in GitHub Actions after push.'
if (-not $Push) { Write-Host 'No remote push was made (use -Push after review).' }
