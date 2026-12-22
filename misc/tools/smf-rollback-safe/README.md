# SMF rollback-safe binary builder

Builds a fail-closed rollback SMF from production baseline `e1b464d66` plus
`rollback-safe.patch`. The binary preserves all candidate `release_handoff_*`
journal fields and skips generic/PFCP recovery for any session with a
`release_handoff_version=1` Release, leaving candidate journal records intact
while serving new sessions.

Usage (uses an existing or disposable worktree; never touches the live prefix):

```bash
misc/tools/smf-rollback-safe/build.sh /tmp/core-rollback-safe e1b464d66 \
  "$(pwd)/misc/tools/smf-rollback-safe/rollback-safe.patch"
```

Validated isolated binary sha256 (install-RPATH build):
`984018e3837a3bd9b62c7e3ca513042c36046ee303aa574a4649dd538ded7952`.
