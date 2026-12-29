# KFCHen fork and upstream updates

KFCHen is the PS5 branch of a GitHub fork of
[ItsJokerZz/nexHEN](https://github.com/ItsJokerZz/nexHEN). The original
Git history, GPL-3.0-or-later license, and upstream attribution are preserved.
The fork keeps nexHEN's `/data/nexHEN` paths and process names for existing
configurations and services.

| Branch or remote | Purpose |
| --- | --- |
| `upstream/release` | Original nexHEN release branch; fetch only |
| `origin/release` | Pristine snapshot of the upstream release branch when forked |
| `origin/kfchen` | KFCHen PS5 changes and CI artifact |

Run this **one command** from the `kfchen` branch to fetch and merge the next
upstream release, check the patch diff, and push the source to the fork:

```powershell
pwsh ./tools/update-upstream.ps1 -Push
```

The script requires a clean worktree, fetches `upstream/release`, and merges
it into `kfchen` without rewriting published commits. It refuses a rewritten
upstream, unrelated remote changes, whitespace errors, and dirty files. If a
merge conflicts, it stops without pushing. Resolve and commit the conflict,
or run `git merge --abort`. Then run the command again. It never force-pushes.
The fork's existing `release` branch is not changed.
On a fresh fork clone, the script adds the verified nexHEN `upstream` remote
and fetches the release ref automatically.

After a push, the GitHub build workflow runs **only the PS5 job** and uploads the
`KFCHen-PS5.elf` artifact. Upstream `release` retains its PS4 and PS5 jobs.

## KFCHen changes kept separate

The ShellUI broker provides shared callbacks for the Store ELF at nexHEN's
`RunScript`, `PUI.Application.Update`, and `ConsoleLog` detours. These are
owned by nexHEN; the Store registers with the broker rather than stacking
another inline jump. The ConsoleLog callback receives messages before
nexHEN's folder handler, so Store-owned messages can be consumed while folder
messages continue through the original handler. The broker descriptor uses
ABI 2. Its rendezvous filename retains `.v1` so a new build detects and
refuses to unload a live ABI 1 image in the same ShellUI process.
The broker path is under `/system_tmp/KFCHen`, while existing nexHEN data
paths remain untouched. The broker and ABI 2 Store client ran together on a
PS5 with firmware 13.20: Latest/Browse, game detail, typed Search, Cart/Back,
and Install availability worked on the original Store. The Install action was
not pressed in this coexistence check. Other firmwares and loader combinations
still need a live check; the Store client was tested separately with another
HEN on 10.20 and 14.42.
After a Store ELF has registered with KFCHen, apply a newer KFCHen build with
**Restart PS5**. A second injection into that live ShellUI process is refused
so its existing Store callbacks remain mapped and usable until restart.
Do not inject stock nexHEN over a live KFCHen session; stock nexHEN does not
participate in this broker's reload guard.

The bundled PS5 kstuff is pinned to
[Pharaoh2k/kstuff-ng-p2k v1.06-p2k.3](https://github.com/Pharaoh2k/kstuff-ng-p2k/releases/tag/v1.06-p2k.3)
in [`tools/kstuff-p2k.lock`](../tools/kstuff-p2k.lock). The prerequisite
helper downloads its versioned ELF and checks SHA-256 before it can enter the
build. A wrong or missing binary fails the build. The runtime still honors an
existing `/data/nexHEN/assets/services/kstuff.elf` override; otherwise it
uses the verified bundled asset when kernel patches are not already active.
An earlier kstuff load remains in place; KFCHen does not replace a running
kstuff payload. To test the pinned build, start from a fresh boot without
loading a separate kstuff first. The firmware gate mirrors the pinned p2k
source's explicit dispatch entries, including 14.00, 14.10, 14.20, 14.22,
14.23, 14.40 and 14.42. Do not turn that gate into a numeric range.

When updating the p2k pin, change the tag, asset name, and SHA-256 together;
verify the release's firmware dispatch table before changing the boot gate.
The upstream sync script does not silently update this pinned dependency.
