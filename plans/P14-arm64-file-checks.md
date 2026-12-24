# P14 — Read files correctly on ARM64

**Status** Not started. Written 2026-12-24 against 0.4.45. Any agent can do
it. It waits for nothing, and it is not urgent.

## Goal

On ARM64, tam-twig's Lua scripts read a file's size, type and owner correctly,
and refuse symbolic links where they should. Nothing changes on x86-64.

## What is wrong today

The scripts use x86-64 values for `struct stat` and for two flags of `open`.
The browser demo in tam-zest runs on ARM64, but holds none of these scripts.
Tried unchanged in its ARM64 guest on 2026-12-24:

- `tam-desktop-mode-helper` read a file of user 1234 and group 567 as user
  567, and said that it is not a file.
- `write_private_file` in `fetch-events.lua` stopped with "Cannot open parent
  directory". The clock cannot save its calendar cache.
- The flags that `session-owner.lua` uses for its lock opened a symbolic link.

## The right values

| | x86-64 | ARM64 |
| --- | --- | --- |
| `O_DIRECTORY` | 0x10000 (65536) | 0x4000 (16384) |
| `O_NOFOLLOW` | 0x20000 (131072) | 0x8000 (32768) |
| Size of `struct stat` | 144 bytes | 128 bytes |

The other `O_` flags in use are the same on both. On ARM64, with musl or
glibc, `struct stat` is:

    st_dev      8 bytes, at 0      st_rdev     8 bytes, at 32
    st_ino      8 bytes, at 8      (padding)   8 bytes, at 40
    st_mode     4 bytes, at 16     st_size     8 bytes, at 48
    st_nlink    4 bytes, at 20     st_blksize  4 bytes, at 56
    st_uid      4 bytes, at 24     (padding)   4 bytes, at 60
    st_gid      4 bytes, at 28     st_blocks   8 bytes, at 64

Then come the access, change and status times, 16 bytes each, at 72, 88 and
104, and 8 spare bytes.

**Changing the order is not enough.** `st_nlink` and `st_blksize` are 4 bytes
on ARM64 and 8 on x86-64. With the new order and the old widths, the guest
read the owner as 0, which is root.

## Files

Under `src/commands` and `src/desktop`. Fourteen in all.

**`struct stat` and flags (8)**

- `tam-desktop-mode/tam-desktop-mode-helper`. Its flags are inside two plain
  numbers: `131265` in `atomic_write_state` and `655426` in `open_lock_file`.
  Write both as named flags. The first is `O_WRONLY`, `O_CREAT`, `O_EXCL` and
  `O_NOFOLLOW`; the second is `O_RDWR`, `O_CREAT`, `O_NOFOLLOW` and
  `O_CLOEXEC`.
- `plugins/fred.agents/bin/tam-agent-usage-antigravity`, `-claude`, `-codex`,
  `-cursor` and `-muse`. Their first 400 lines or so are the same, so make the
  same edit in each.
- `plugins/fred.monitor/fred-monitor-layout` and `fred-monitor-state`.

**`struct stat` only (2)**

- `shell/host/registry.lua` and `shell/host/settings_store.lua`. They call it
  `TamRegStat`, so a search for `struct stat` misses them. The second loads the
  first in the same Lua state, so keep the two declarations identical.

**Flags only (2)**

- `plugins/fred.clock/fetch-events.lua` and `session/session-owner.lua`.

**Declared and never used (2)**

- `tam-macro/tam-macro` and `tam-session-bench/tam-session-bench`. Delete
  `struct stat`, and any typedef that nothing else then uses.

## How

- Choose the values by `ffi.arch`: `x64` or `arm64`. Stop with a plain error on
  any other. The x86-64 declarations stay exactly as they are.
- The seven plugin scripts and `fetch-events.lua` call `pcall(ffi.cdef, ...)`,
  which hides a mistake in a declaration. Choose the values, and raise the
  error, outside that call.
- Keep each script standalone, as now. See Open points.

## Steps

1. Claim the 14 files, `tests`, `VERSION`, `ROADMAP.md`, `work` and this plan.
   Run the tests below before any change, and note what already fails.
2. Add a test that asks each of the ten scripts with a `struct stat` for a
   file's size, type and owner, and compares them with what `stat -c` prints.
   It checks that the scripts with flags refuse a symbolic link, and that they
   can open a folder. Some scripts must first export their stat function, as
   the helper does with `M._stat`. Use a file whose owner and group differ when
   the test runs as root. Make it able to run in the guest.
3. Run it in the guest and see it fail.
4. Fix the 12 files and delete the two unused declarations. Bump to the next
   free patch version.
5. Run all the tests again, and the new test in the guest.
6. Commit and push `dev` only. Set the status here, and write a work record,
   WHATNOW and the ROADMAP line. Install nothing on the live desktop.

## Tests

- `make test`. It includes `make test-session`. It reads the whole tree, so
  hold the checkout with `--exclusive` or agree the time. Run it outside an
  agent sandbox, because it binds Wayland sockets.
- `make test` does not run the plugin tests. Run each file of
  `src/desktop/plugins/fred.agents/tests`, `fred.clock/tests` and
  `fred.monitor/tests` with:

      lua tests/run.lua FILE

  They are separate files, so several can run at once.
- On 2026-12-24, 12 of the 16 plugin test files passed. One failed with nothing
  changed: "slow server deadline" in `fred.clock/tests/test_limits.lua`. It is
  not part of this plan. Three in `fred.monitor/tests` were not run:
  `test_monitor_actions_staged.lua`, `test_runtime.lua` and
  `test_tam_pane_preview_headless.lua`. Read them first, in case they open
  windows or need a session.
- **In the guest.** "Checking in the guest" in tam-zest's
  `plans/P06-bd03-arm64-lua.md` says how to run a script as root there. It needs
  a built tam-zest, takes seconds and makes no new disk image. Put tam-twig's
  `src` and the new test in its `out` folder. Load each script in its own
  `tam-moon` process, because several declare the same structures.

## Done when

- The new test fails in the guest before the fix and passes after it. It passes
  on x86-64.
- No other test does worse than before.
- No x86-64 value of the two flags, and no x86-64 `struct stat`, is left in
  `src` outside a choice by `ffi.arch`.

## Risks

- A wrong layout gives wrong answers and no error. Only the guest shows it.
- `session-owner.lua` starts the desktop session. An error there stops people
  from logging in to the desktop, so test it before anyone installs it.

## Open points

- Fred has not yet said whether to keep the values in each script or move them
  all to libtam's `tam.posix`. This plan keeps them in the scripts, which is the
  smaller change. Sharing would remove the copies, but tam-twig's scripts do
  not use `tam.posix` today, and it would have to wait for the ARM64 fix there
  (BD03 in tam-zest). Go ahead with this plan unless he chooses otherwise.
