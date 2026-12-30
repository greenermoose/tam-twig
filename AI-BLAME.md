# AI blame

This file says how tam-twig records which AI did what: which harness and
model did each piece of work, what it was asked, and which commits came
of it. The repository follows the
[Tamlinux AI blame standard](https://github.com/greenermoose/tamlinux/blob/main/work/ai-blame-standard.md).

Work is handed from session to session in `work/`, as `work/README-work`
describes:

- `work/WHATNOW` says what was just done and what comes next, in detail.
  A new session reads it first.
- Each work session has one plain-text record, `work/W<number>-<name>`.
  It names the AI harness and model with the version checked at the
  time, quotes the prompts that steered the work, lists its commits, and
  says what failed.
- Commits made with AI help carry `Co-authored-by:`, `AI-Tool:` and
  `AI-Model:` trailers, so `git log` and `git blame` show which AI wrote
  each line.
- Transcripts are kept privately by the author.

| Milestone | Tool | Model | Record |
| --- | --- | --- | --- |
| Quick Launch editor (0.4.104) | Codex 0.180.0 | gpt-6.2-sol | [W150](work/W150-quick-launch-editor) |
| One key repeat setting (0.4.99) | Claude Code 2.1.358 | claude-sonnet-5-6 | [W146](work/W146-key-repeat) |
| Selected bar item for the open panel (0.4.84) | Claude Code 2.1.358 | claude-sonnet-5-6 | [W132](work/W132-selected-dock-item) |
| Go menu shows a section on hover (0.4.85) | Claude Code 2.1.358 | claude-sonnet-5-6 | [W133](work/W133-go-menu-rail-hover) |
| System section in the Go menu, one height (0.4.87) | Claude Code 2.1.358 | claude-opus-5-6 | [W135](work/W135-go-menu-system-section) |
| About in the Go menu's rail (0.4.90) | Claude Code 2.1.358 | claude-opus-5-6 | [W138](work/W138-go-menu-about) |
| Go menu grows to fit the display (0.4.88) | Claude Code 2.1.358 | claude-opus-5-6 | [W136](work/W136-go-menu-grows) |
| Native screenshot and region picker (0.4.80) | Codex 0.180.0, Claude Code | gpt-6.3-astra, claude-sonnet-5-6 | [W130](work/W130-native-capture) |
| Agent tab resize regression (0.4.69) | Codex 0.180.0 | gpt-6.3-astra | [W119](work/W119-agents-hover) |
| Merged-usr `/usr/bin/openrc` detection for Gentoo (0.4.32) | Antigravity (agy) 1.6.1 | Gemini Helium (High) | [W82](work/W82-gentoo-openrc-detect) |
| Version widget parity and staged notes lookup | Antigravity 1.5.25 | Gemini 4 Neon (Medium) | [W55](work/W55-version-widget-parity) |
| Monitor panel routing | Codex 0.174.0 | gpt-6.1-terra | [W51](work/W51-monitor-routing) |
| Native prototype | Codex 0.172.0 | gpt-6.2-sol | [W1](work/W1-native-dock) |
| Dock research and parity roadmap | Codex 0.172.0 | gpt-6.2-sol | [W2](work/W2-dock-research) |
| macOS and Windows UI research | Codex 0.172.0 | gpt-6.2-sol | [W3](work/W3-macos-windows) |
| Influential docks and Raycast research | Codex 0.172.0 | gpt-6.2-sol | [W4](work/W4-influential-docks) |
| Dock roadmap and milestones | Codex 0.172.0 | gpt-6.2-sol | [W5](work/W5-dock-roadmap) |
| 0.1.0 prototype desktop trial | Codex 0.172.0 | gpt-6.2-sol | [W6](work/W6-prototype-trial) |
| Bottom-edge pointer verification | Codex 0.172.0 | gpt-6.2-sol | [W7](work/W7-bottom-edge-input) |
| 0.1.1 live layout | Codex 0.172.0 | gpt-6.2-sol | [W8](work/W8-live-layout) |
| Series milestones through 0.8.x | Codex 0.172.0 | gpt-6.2-sol | [W9](work/W9-series-milestones) |
| Anchored go | codex 0.172.0 | gpt-6.2-sol | [W10](work/W10-anchored-go) |
| 0.1.3 narrow-bar overflow | Codex 0.172.0 | gpt-6.2-sol | [W11](work/W11-overflow) |
| 0.1.4 native menu routes and preview | Codex 0.172.0 | gpt-6.2-sol | [W12](work/W12-menu-routes) |
| 0.1.5 native menu catalog parity | Codex 0.172.0 | gpt-6.2-sol | [W13](work/W13-menu-catalog) |
| 0.1.6 native select and input prompts | Codex 0.172.0 | gpt-6.2-sol | [W14](work/W14-menu-prompts) |
| 0.2.0 native menu parity trial | Codex 0.172.0 | gpt-6.2-sol | [W15](work/W15-menu-parity-trial) |
| 0.2.1 Native workspaces and indicators | Codex 0.172.0 | gpt-6.2-sol | [W16](work/W16-native-widgets) |
| 0.2.2 Native Tamlinux version widget | Codex 0.172.0 | gpt-6.2-sol | [W17](work/W17-version-widget) |
| 0.2.3 Native clock and read-only agenda | Codex 0.172.0 | gpt-6.2-sol | [W18](work/W18-native-clock) |
| 0.2.5 Native weather | Codex 0.172.0 | gpt-6.2-sol | [W19](work/W19-native-weather) |
| 0.2.6 Native tides with a drawn curve | Claude Code 2.1.332 | claude-opus-5-5 | [W20](work/W20-native-tides) |
| 0.2.7 Weather icons and bar centering | Claude Code 2.1.332 | claude-opus-5-5 | [W21](work/W21-bar-fixes) |
| 0.2.8 Calendar panel | Claude Code 2.1.332 | claude-opus-5-5 | [W22](work/W22-calendar-panel) |
| 0.3.0 Weather curve, calendar split and keyboard controls | Codex 0.172.0 | gpt-6.2-sol | [W23](work/W23-weather-calendar-keyboard) |
| 0.3.2 Native sysinfo with C-native probe | Cursor 3.32.4 | composer | [W25](work/W25-native-sysinfo) |
| 0.3.3 Native network widget | Cursor | composer | [W26](work/W26-native-network) |
| 0.3.4 Native Bluetooth widget | Cursor | composer | [W27](work/W27-native-bluetooth) |
| 0.3.5 Native audio widget | Cursor | composer | [W28](work/W28-native-audio) |
| 0.3.6 Overflow icon grid | Cursor | composer | [W29](work/W29-overflow-grid) |
| 0.4.2 Source-install and session rehearsal | Antigravity CLI (agy) | Gemini 4 Neon (Medium) | [W37](work/W37-source-install-rehearsal) |
| 0.4.3 Quickshell rollback rehearsal on tam-pane | Antigravity CLI (agy) | Gemini 4 Neon (Medium) | [W38](work/W38-rollback-rehearsal) |
| Dock switches to libtam JSON | Codex 0.172.0 | gpt-6.2-sol | [W39](work/W39-libtam-json) |
| 0.4.4 Native tray and device D-Bus | Codex 0.172.0 | gpt-6.2-sol | [W40](work/W40-native-dbus) |
| 0.4.5 hover stability (avoid forcing Overflow on mouseover) | Antigravity 1.5.22 | gemini-4-neon-medium | [W41](work/W41-hover-no-overflow) |
| Native clipboard commands | Codex 0.173.0 | gpt-6.2-sol | [W42](work/W42-native-clipboard) |
| Scoped desktop app launch | Codex 0.173.0 | gpt-6.2-sol | [W43](work/W43-scoped-app-launch) |
| 0.4.8 hover opens panels ephemeral, click pins them; notes panels fill width, overflowing label text top-aligns | Muse Code | Muse Spark | [W44](work/W44-hover-open-ephemeral) |
| 0.4.9 Dock panel lifetime and layout | Codex 0.173.0 | gpt-6.2-sol | [W46](work/W46-dock-panel-lifetime) |

Codex 0.173.0 with gpt-6.2-sol assisted with the
[LuaJIT test migration](work/W47-luajit-tests).

Claude Code 2.1.346 with claude-sonnet-5-5 fixed the
[headless test's socket name](work/W66-headless-socket-name).

Codex 0.177.3 with gpt-6.2-sol fixed the desktop test's terminal close
argument. [W67](work/W67-test-battery-close).

Muse Code 1.4.28 with muse-ember-1.1 fixed the fred.agents collectors'
JSON null decoding (fred.agents 2.0.11).
[W68](work/W68-agents-null-decode).

Claude Code 2.1.352 with claude-opus-5-5 fixed the desktop start blocked by a
failed session unit (0.4.23).
[W74](work/W74-failed-unit-blocks-start).

2026-12-19: Claude Code `2.1.353` (Claude Opus 5.5) moved `tam-input` to the
libtam Compose matcher (0.4.29). [W79](work/W79-shared-compose).

2026-12-20: Claude Code `2.1.353` (Claude Opus 5.5) ran the session under
runit (0.4.30). [W80](work/W80-runit-session).

2026-12-20: Claude Code `2.1.353` (Claude Opus 5.5) moved the desktop mode
test windows from Foot to `tam-last`. [W81](work/W81-desktop-mode-tam-last).

2026-12-21: Claude Code `2.1.354` (Claude Opus 5.6) added the notification
server, on-screen display, Do Not Disturb and history (0.4.33 to 0.4.35).
[W85](work/W85-notifications).

2026-12-22: Claude Code `2.1.356` (Claude Opus 5.6) made the dock tests stop
the dock's helpers before removing their folder.
[W87](work/W87-dock-test-helpers).

2026-12-22: Claude Code `2.1.356` (Claude Opus 5.6) gave the monitor widget a
test mode (0.4.38). [W88](work/W88-monitor-test-mode).
2026-12-23: Claude Code `2.1.357` (Claude Opus 5.6) stopped an open menu from
redrawing when nothing changed (0.4.39). [W89](work/W89-quiet-menu-checks).
2026-12-23: Claude Code `2.1.357` (Claude Sonnet 5.6) started IBus without the
GTK emoji extension (0.4.40). [W90](work/W90-ibus-no-emoji).
2026-12-24: Claude Code `2.1.358` (Claude Sonnet 5.6) passed the software
drawing settings to menu-started apps (0.4.41).
[W91](work/W91-software-drawing-env).
2026-12-24: Claude Code `2.1.358` (Claude Sonnet 5.6) started menu and pinned
applications without GTK (0.4.42). [W92](work/W92-menu-launch-without-gtk).
2026-12-24: Claude Code `2.1.358` (Claude Sonnet 5.6) fixed the stale Apple
brightness tests (0.4.43). [W93](work/W93-apple-brightness-tests).
2026-12-24: Antigravity (agy) `1.6.4` (Gemini Neon Medium) completed KB01,
using Menu as Compose everywhere (0.4.44). [W94](work/W94-compose-menu.md).
2026-12-24: Antigravity (agy) `1.6.4` (Gemini Neon Medium) completed KB02,
removing Hyprland from `tam-macro` (0.4.45). [W95](work/W95-remove-hyprland-tam-macro.md).
2026-12-24: Antigravity (agy) `1.6.4` (Gemini Neon Medium) completed KB06,
delivering macros without the clipboard via `tam-pane msg insert-text`
(0.4.46). [W96](work/W96-macro-direct-insert.md).
