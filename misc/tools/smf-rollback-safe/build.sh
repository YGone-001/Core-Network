#!/bin/bash
# Build a fail-closed rollback-safe SMF binary from production baseline e1b464d66.
# Run in a disposable worktree; does not modify the live install prefix or journal.
set -euo pipefail
SRC=${1:-/tmp/core-rollback-safe}
BASE_SHA=${2:-e1b464d66a1bce25b4e4373347323301a6f6b613}
PATCH=${3:?rollback-safe.patch required}
STAGE=${4:-/usr/local/src/xcloud-5gs/build/stage-journal-gate/rollback-safe}
if [ ! -d "$SRC/.git" ] && [ ! -f "$SRC/.git" ]; then
    git -C /usr/local/src/xcloud-5gs worktree add --detach "$SRC" "$BASE_SHA"
fi
git -C "$SRC" diff --quiet || { echo "rollback source worktree is dirty" >&2; exit 1; }
git -C "$SRC" apply "$PATCH"
cd "$SRC"
meson setup build >/dev/null
meson configure build -Dprefix=/usr/local/src/xcloud-5gs/install >/dev/null
ninja -C build src/smf/smfd >/dev/null
DESTDIR="$STAGE" ninja -C build install >/dev/null
find "$STAGE" -path '*bin/smfd' -print -exec sha256sum {} \;
