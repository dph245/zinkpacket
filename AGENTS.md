# AGENTS.md

Rules for AI-assisted contributions to ZInkCore and its ZephCore base. They apply to human contributors too. Read the section of
`docs/DESIGN.md` (invariants, layer rules) and `docs/ARCHITECTURE.md` (component reference) for the area you
touch before writing code. Decisions are in `docs/adr/`.

## Project scope and stack

- ZInkCore is a history-preserving fork of ZephCore, the Zephyr RTOS port of Arduino MeshCore. The
  fork's focus is a native, low-power E-Paper UI for the Elecrow ThinkNode M1 Companion. Preserve
  MeshCore interoperability, existing CLI commands, radio operation and Companion app behavior.
- Preserve original MeshCore's frequency configuration freedom in ZInkPacket, within the radio hardware's
  limits. Do not hard-code regional band limits in the firmware. The optional `radio.txband` setting defaults
  to `off` and applies to MeshCore and AX.25 alike, using the active modem bandwidth and shared airtime
  accounting. Keep specific band limits in the configuration of the device or test that needs them.
- The M1 has an nRF52840, SX1262 and 200×200 monochrome SSD1681 panel. Reuse the Zephyr
  character framebuffer (CFB), frontlight, button and buzzer drivers. InkCore was a design reference.
  Implement the UI with existing Zephyr and ZephCore interfaces. Do not import InkCore code.
  InkCore assets may be reused case by case when the exact asset and any incorporated material
  have documented provenance and licenses that permit the intended use and redistribution.
  Record the source revision and carry the required notices and license texts in the repository
  and with distributed firmware. Apply the same provenance and license checks to other added assets.
- Firmware is C/C++ with Zephyr, west, CMake/Ninja, Kconfig and devicetree. The manifest
  `zephcore/west.yml` pins Zephyr and imports its modules. CI uses Zephyr SDK 1.0.1. Python powers
  the native-test harness, board manifests and release catalog. See `docs/BUILDING.md` for toolchains,
  vendor blobs and platform setup, and `tests/README.md` for host prerequisites.
- Each image chooses one role at build time (Companion, Repeater, Room Server, Observer or KISS
  modem). The mesh engine is in `zephcore/src/` and `zephcore/include/mesh/`, protocol
  helpers in `zephcore/helpers/`, role policy in `zephcore/app/`, hardware implementations in
  `zephcore/adapters/` and presentation in `zephcore/helpers/ui*`. Wire concrete components at the
  composition roots. Keep dependencies downward and board specifics in the platform layer.
- See [PROJECT_STATUS.md](PROJECT_STATUS.md) for the branch handover and verification record.
  The [M1 guide](docs/THINKNODE_M1_EINK.md) owns the detailed button behavior and measured milestones.
- ADR 0003 defines devicetree overlay precedence, ADR 0004 preserves interoperable BLE privacy,
  ADR 0005 explains the Zephyr revision pin, and ADR 0008 defines the storage and settings backend.
  Consult ADRs 0001, 0002 and 0011 for the ESP32 boot, USB and OTA paths.

## Produktvarianten und Buildprofile

ZInkPacket verwendet eine gemeinsame, modular aufgebaute Codebasis.

Neue Kombinationen aus Hardware, Betriebsrolle, Protokollen und Schnittstellen werden ausschließlich bedarfsgerecht eingeführt.

Bei einer konkreten Anfrage werden technische Machbarkeit, Ressourcenbedarf, praktischer Nutzen und Wartungsaufwand geprüft.

Keine vorsorgliche Implementierung sämtlicher theoretisch möglicher Kombinationen.

Bestehende Produktvarianten und deren Funktionen bleiben erhalten. Nicht benötigte Komponenten sollen möglichst zur Compilezeit ausgeschlossen werden.

## Working with the maintainer

- Begin hardware, protocol and power investigations with source and evidence at named revisions.
  Cite paths, symbols and measurements. Label hypotheses and verify the exact build or binary
  under discussion. An analysis-only task does not authorize edits, builds, flashing or radio tests.
- Work in small, individually verifiable milestones and stop at the requested scope. Keep independent
  UI and branding changes separate. Isolate a failing test and establish its intended boundary
  before touching production logic or fixtures.
- Report the exact checks, targets, roles and untested areas. Measure flash and static RAM using
  comparable ELF/linker builds. UF2 file size includes framing and padding. Build success gives
  no panel, BLE latency, peak stack or battery measurements.
- Preserve existing work and Git ancestry. Verify backups before any history recovery, including
  hidden and ignored files in the backup scope. Keep credentials and private keys out of
  documentation, logs, fixtures, release assets and version control.
- `upstream` is ZephCore and `origin` is the ZInkCore repository on GitHub (`git@github.com:dph245/ZInkCore.git`).
  Inspect the current branch, merge base and remote
  tracking before integrating. Never force-push a development branch. Commit, push, publish,
  flash or erase when the current task authorizes that action.

## M1 UI contracts and pitfalls

- Mesh, contacts and reception state belong to the main thread. Send display events through the
  existing notification interface, hand actions back through `ui_mesh_actions`, and render
  snapshots on the existing system workqueue. Reuse the 5,000-byte framebuffer and existing
  debounce, frame-signature suppression, frontlight and anti-ghosting paths. Coalesce new events
  without repeatedly postponing the scheduled refresh. Use one-shot expiry timers where needed.
- Nearby is passive Last Heard. Use the immediately received flood's last hop and the corresponding
  RX measurements. A validated direct repeater advert can contribute its sender. A contact timestamp
  or `out_path_len` provides no evidence of direct reception. Preserve ambiguity in hash matching
  as in PocketMonitor and display a `?` on all one-byte hops. Keep the table bounded, update it
  only with Nearby open and expire entries by monotonic time. Do not add DISCOVER, TRACE, ADVERT
  or periodic radio traffic. Reception alone cannot establish distance or a working return path.
- Preserve full-page navigation without a selection marker and show only the active sort metric.
  Measure available pixels before shortening names. For font changes verify both the UTF-8
  conversion and the CFB font linked into the firmware, including its glyph range and layout.
  Keep the 8×16 font's license with the font and artifact handoff when applicable.
- Preserve `MeshCore-` discovery compatibility, the stored node name, GAP name and BLE bonds.
  ZInkCore branding is user-facing and preserves the ZephCore base version in `ver`.
  `ZEPHCORE_FIRMWARE_VERSION` in `zephcore/CMakeLists.txt` feeds the device version and release tag.
- Role switches between Companion and server storage layouts can format the volume. Export
  identity before an authorized switch. LittleFS stores the identity and settings, while BLE
  bonds live in NVS on M1. The formatter erases both internal storage partitions and detected
  external QSPI. Judge completion by the CDC output, since DFU reboot also follows an error.
  For UICR analysis include startup code and devicetree, especially M1's NFC pins as GPIO.

## How a change is judged

1. **Find the root cause.** The PR states the cause and the evidence for it (datasheet section, register dump,
   log, trace). If the cause is not known, say so; do not ship a guess.
2. **No band-aids.** Do not add a retry, delay, timeout, re-init, read-back check or watchdog to make a symptom
   go away. Recovery code is accepted only for a named, understood hardware failure, in the layer that owns the
   state, with its bound (`docs/DESIGN.md` §8.7). There is no hardware watchdog and none will be added.
3. **The smallest change that fixes it.** Close what is reachable today, not what might be reachable later. No
   speculative guards, build asserts, new abstractions, options or refactors riding along. One concern per PR.
   If the diff is larger than the bug, expect to be asked to cut it.
4. **Do what upstream MeshCore does** when it already solves the problem, unless ours can be more accurate at no
   compatibility cost (`docs/DESIGN.md` §9).
5. **Reuse before you write.** Before adding code, look for what already does the job, in this order: this repo
   (a helper in `helpers/`, an adapter, the pattern the surrounding code uses), Zephyr (a subsystem, a `sys/`
   utility, a driver API), a module already in the west manifest. Use it the way the surrounding code does. Do
   not add a library or a west project for a few lines.
6. **Comment diet.** A comment says what the code does or the invariant it keeps, in a few lines. Rationale,
   history, incidents, measurements and rejected alternatives go in the PR description and `docs/`, not in code.
   Do not comment the obvious.
7. **Fix it for every board.** A fix or feature that concerns behaviour goes in the common path, for all
   platforms and roles. Do not scope it to the board or SoC family where it was found or tested, and do not
   exclude a platform because the problem cannot happen there today; a later port or Zephyr bump can make it
   real. Untested boards still get the change; the PR says which hardware it ran on.
8. **Gate on the capability, never on the name.** The only reason to gate code is that the hardware is absent,
   and the test for that is a devicetree node or property, or a Kconfig symbol for the feature. Never
   `CONFIG_SOC_*`, `CONFIG_BOARD_*` or a board name as a stand-in for "has this part" or "has this bug". A board
   that lacks the hardware then carries no code for it, and a new board that has it gets the behaviour for free.
9. **A real platform difference is stated as one.** If something truly is specific to one SoC or chip (an
   erratum, a vendor blob, a peripheral that exists nowhere else), it lives in that platform's layer and the PR
   cites the source that makes it specific. "Only seen on X" is not that.
10. **Chip state belongs to the driver.** A register or mode is set inside the driver, while the chip is awake and
   under the driver's lock, and must survive every sleep the driver uses (SX126x: the warm-start retention
   list). A write from an adapter hook after `begin()` is lost at the next sleep. Bus errors are returned to the
   caller, not discarded with `(void)`.

## Invariants: do not change without an ADR

- Byte compatibility with Arduino MeshCore on the air and on the companion protocol; `prefs.json` format.
- Settings persist in `prefs.json` only. The legacy binary prefs files are frozen: no new fields in
  `PrefsCodec`, no change to its size constants or to the pinned offsets and lengths in its tests
  (`tests/support/prefs_layout.h`).
- The wall clock only moves forward.
- Mesh, GPS state and UI run on the main thread; loops are event-driven, no polling. A button, UI or work-queue
  thread that needs the mesh or the Bluetooth host sets a flag in `pending_ui_actions` and lets
  `mesh_handle_ui_actions()` make the call on the main thread; it never calls in directly.
- No heap in the packet path. Companion builds are RAM-bound.
- Never write to a peripheral that was not cleanly identified first.
- BLE: no proactive SMP Security Request, keep `BT_LE_ADV_OPT_USE_IDENTITY` (ADR 0004), leave connection
  parameters alone.
- Files ported from MeshCore (listed in `.editorconfig`) keep upstream's text verbatim; every change in them is
  fenced `// ZEPHCORE:`. Do not restyle or de-duplicate them.
- `zephcore/patches/zephyr`: one patch owns each Zephyr file.
- `board.conf` does not repeat what a parent conf or the devicetree already provides.

## Mechanics

- Branch from the fork's `zinkcore/dev`, target it and rebase instead of merging.
- After a rebase, re-read the whole diff against `zinkcore/dev`: a branch older than the code around it can undo newer
  work without a conflict.
- Tabs for indentation, except the upstream-ported files.
- Build with `--pristine` when the board or role changes; ESP32 S3/C-series repeaters need `--sysbuild`.
- Host tests: `python3 tests/run.py run --sanitize` (Linux or WSL). A new case is a `TEST()` in `tests/unit/`.
  A failing pinned test is a finding: do not edit the pinned values to make it pass.
- Logic that runs without hardware (a protocol parser, a state machine, a timing rule, a `// ZEPHCORE:` change
  to upstream behaviour) comes with host tests that pin it. Driver code in a Zephyr patch counts too: extract the
  functions from the patch at configure time, as `tests/support/extract_sx126x_helpers.py` does, and fake the bus.
- A changed `zephcore/patches/zephyr` patch must apply to the pinned Zephyr; check it before pushing.
- Remove what the change orphans: a hook, API or Kconfig symbol left with no user goes in the same PR. Grep
  docs, comments and patch headers for every name and number you changed.
- Before changing a function's signature, return value or behaviour, grep every caller. Fix a bug in the shared
  function, not in the one caller where it showed up; in an upstream-ported file the fix is still fenced
  `// ZEPHCORE:`.
- Code that is moved, merged or de-duplicated keeps its error handling, bounds checks and lock scope. A refactor
  that drops one is a bug, not a cleanup.
- PR CI runs the host tests only. Build every board you touched and one you did not, and run each role you
  changed. Releases build from `zephcore.yml` alone, so nothing may depend on a hand-passed fragment. A role or
  fragment no `zephcore.yml` row builds goes into the "compile-only roles" step of `.github/workflows/build.yml`.
- A new role or composition root puts every part the board has into a defined state, used or not: GPS parked,
  LEDs off, display blanked, as `src/server_main_common.cpp` does.
- New board: `zephcore.yml` without `release:`, then `python zephcore/scripts/board_manifest.py check` and
  `... docs`.
- Docs in the same PR: a clause in `docs/ARCHITECTURE.md` when behaviour, an interface or a limit changes;
  `docs/CLI_commands.md` for any CLI change; an ADR when a decision is taken or reversed; the next release's
  `releasenotes/RELEASE_NOTES_<firmware-version>.md` for anything a user sees (for example,
  `RELEASE_NOTES_0.2.0-zinkcore.md`).

### Updating from ZephCore dev

1. Fetch `upstream/dev` from ZephCore. Record the exact incoming commit, the previous ZephCore base,
   and the ZInkCore tip that contains the fork work to carry forward, including Nearby.
2. In an isolated checkout, create a new integration branch from that ZInkCore tip. Run
   `git rebase --onto <incoming-zephcore-dev> <previous-zephcore-base>`. Review the result against both
   the incoming ZephCore commit and the original ZInkCore tip. Keep upstream implementations of fixes
   already present there and carry forward applicable fork regression tests, including the SX126x CAD
   symbol-encoding test.
3. Run the rebased tree's host suite normally and with ASan/UBSan using its documented runner syntax.
   Use a separate west workspace at the rebased manifest's pinned revisions. Build ThinkNode M1 Companion,
   ThinkNode M1 Repeater and LilyGO T-Echo Companion from pristine build directories. Record the commit,
   build and test results. Track M1 Nearby, RF reception and E-Paper wake as hardware checks.
4. Keep the existing development branches intact. Publish the integration branch to the GitHub
   `origin` when requested, and agree on branch promotion separately.

## Build and artifact delivery

- Set up a west workspace with `west init -l zephcore` and `west update`, or use the dev container.
  Reuse matching modules if available. Build patches can modify dependency worktrees, so keep a
  separate writable workspace for fork patches and protect reference checkouts.
- Run `west build -b thinknode_m1 -d build-m1-companion zephcore --pristine` for the default
  Companion. For the Repeater use a separate build directory and add
  `-- -DEXTRA_CONF_FILE=boards/common/repeater.conf`. Consult `docs/BUILDING.md` before building other
  roles or platforms. Manifest rows define release builds and emitted formats.
- Linux CI uses `python3 tests/run.py run --sanitize`. If sandbox restrictions
  prevent LeakSanitizer from running, a rerun with `ASAN_OPTIONS=detect_leaks=0:halt_on_error=1`
  validates ASan and UBSan with leak detection disabled. Record that scope.
- On request, deliver a versioned M1 UF2 in `firmware/` and verify the copied artifact against
  `zephyr.bin`. Check UF2 block numbering, address range and payload, allowing final `0xff` padding.
  Record the commit, board, role and hash. `firmware/` is ignored by Git. A code push does not
  transfer a local UF2.
- The GitHub release workflow in `.github/workflows/build.yml` runs on a push to `master`. It builds
  the matrix, publishes versioned releases and updates the `firmware-dist` provider catalog for
  regular releases. Reusing the firmware version replaces that release and tag. Pre-releases
  skip catalog publishing. See `docs/PROVIDER_CATALOG.md` and verify the target before publishing.

## PR description

- Cause, fix, and what was deliberately left out.
- Which boards it was built for, and which hardware it actually ran on. Never claim hardware verification that
  was not done.
- Flash and RAM delta when code is added to a common path.
