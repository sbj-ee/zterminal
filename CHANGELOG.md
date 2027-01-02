# Changelog

All notable changes to zterminal. The version is the single
`project(zterminal VERSION x.y.z)` in `CMakeLists.txt`; every pull request bumps
it ([semantic versioning](https://semver.org/): patch for fixes and
documentation, minor for features) and adds an entry here. Releases are
tagged `vX.Y.Z`, published by `.github/workflows/release.yml`, and signed with
minisign (from 1.3.0; see [docs/RELEASING.md](docs/RELEASING.md)). The entries
below 1.5.1 are summarized from the GitHub Releases and tags.

## 1.14.2 — 2027-01-01

### Changed
- **macOS in-place updates.** The updater replaces zterminal.app from the verified disk image and offers **Restart Now** or **Later**. The previous copy is kept until the new version starts. If zterminal can't replace itself, it opens the disk image for a manual install, as before.

## 1.14.1 — 2026-12-31

### Changed
- **macOS signing and notarization.** Release builds sign the app, its bundled libraries, Qt frameworks and plugins, and the `zterminal-askpass` helper with an Apple Developer ID inside-out, using the hardened runtime and no entitlements. The app and the DMG are notarized by Apple and stapled before checksums are written. A release fails before publishing if any of the six required Apple repository secrets is missing. Pull request and local builds remain ad-hoc signed. `tools/macos/check-bundle.sh` accepts the signature directory and the stapled notarization ticket.

### Tests
- `macos_bundle_checker`: accepts ad-hoc signed bundles, signature directories, and a regular-file notarization ticket; rejects invalid ticket and signature entries, mismatched signatures, and releases missing any Apple secret; checks inside-out signing order.

## 1.14.0 — 2026-12-28

### Added
- **Session folders.** The Sessions dialog can create, rename and delete folders in the Saved Sessions tree. Use the **New Folder…** button under the tree, or right-click a folder, a session or empty space. A new folder stays visible while it is empty, across dialog reopens and app restarts, until it is deleted; empty folders are stored in the `[folders]` group of `<config>/zterminal/folders.ini`, next to the folder colors. Folder names are trimmed and normalized like session folder paths, and `/` makes subfolders. Empty names, duplicates and the reserved names Favorites and Recents are refused. **Delete Folder…** never deletes sessions: the sessions in the folder and its subfolders move to the top level (ungrouped), after a confirmation that says how many sessions will be moved. An empty folder is deleted right away. Renaming a folder also renames its empty subfolders.

### Changed
- **Folder picker.** The **Folder** field on the right of the Sessions dialog is now an editable combo box listing all known folders, so you can pick an existing folder or type a new one. It stays in sync when folders are added, renamed or deleted and when sessions are dragged.
- **Drag and drop.** Dragging sessions onto a folder moves them into it, and dragging them onto empty space or a top-level session moves them to the top level, as before. Drops onto the **Favorites** and **Recents** lists, and onto sessions listed in them, are rejected, so those lists never become folders. Folders and the Favorites and Recents lists cannot be dragged.

### Fixed
- **Font size box.** In the Sessions dialog, the font size box showing "Default" could clip the left edge of the text on macOS. The box is now sized from the width of "Default" plus the style's frame and buttons, and the font list shrinks instead of squeezing it.

### Tests
- `tst_sessionorg`: empty folders persist in `folders.ini` alongside colors and show in the tree; folder name validation; renaming updates sessions, empty subfolders and the Folder field; deleting a folder moves its sessions to the top level (confirmation wording, cancel, empty folder); drag-and-drop into a folder, out to the top level, and rejected drops on Favorites and Recents; the editable Folder combo box and its sync; the font size box is wide enough for "Default".

## 1.13.3 — 2026-12-27

### Changed
- **Faster terminal painting.** The terminal view now redraws only the columns a repaint touches, plus one cell on each side for glyphs that spill past their cell, and it starts one column earlier when the repaint begins on the right half of a double-width character (before, that half could be left erased). Neighbouring cells with the same background colour are filled together when that paints the same pixels, and the font is changed only when bold or italic changes. Runs of printable ASCII with the same style and colour and no underline or strike-through are drawn as one string, but only when a check made on each font change shows the font draws them exactly as cell by cell (fonts with ligatures, such as Fira Code, keep drawing cell by cell). Cells are read into a reused row buffer, so painting no longer allocates a string per cell. Output is pixel-identical to 1.13.2. On a 40x160 grid, a full repaint of plain text went from about 9.7 ms to 2.1 ms, of mixed styles from about 11.4 ms to 7.0 ms, and a one-cell repaint from about 0.5 ms to 0.2 ms.
- **Sessions dialog split into smaller widgets.** `SessionDialog.cpp` (about 1,800 lines) now builds its saved-sessions sidebar and its SSH, serial and appearance sections from `SessionTreeWidget`, `SshSettingsWidget`, `SerialSettingsWidget` and `AppearanceSettingsWidget`. The layout, shortcuts, tab order, widget names and behaviour are unchanged.

### Tests
- `tst_view`: partial repaints of every column and row, including rects that start mid-cell and on the right half of a wide character, match a full repaint across three fonts and three sizes; styled runs, selection and Find highlights are checked, including after single-cell repaints.

## 1.13.2 — 2026-12-27

### Fixed
- **Hardening from a code review.**
  - Vault: when saving the vault fails, the error message now names the step that failed. Before, it could show an unrelated error left over from an earlier call.
  - SSH options: the value of `-o HostName=...`, `-o User=...` and `-o Port=...` is unquoted the way ssh does it, including single quotes and backslash escapes. The stored-password binding now matches the target ssh really connects to when the value is written as `'...'`.
  - Program clipboard writes (OSC 52): bidirectional controls, zero-width and other invisible format characters, and Unicode tag characters are removed from the text, as they are for titles and pastes. Target `s` (select) now sets the selection instead of the clipboard. Terminal > Reset drops a clipboard write or title that was still arriving.
- **No blocking on the UI thread.**
  - Closing a session no longer waits up to half a second for the child to exit. The child is stopped and reaped in the background, and is killed if it ignores the hangup.
  - The stored password is handed to `zterminal-askpass` without blocking. A peer that connects and never reads is dropped after 2 seconds, and the real helper can still connect.
  - `ssh -G`, which finds the real target for the stored password, now runs without blocking the window. ssh starts once it answers.

### Changed
- Update checks and downloads have size limits: 2 MiB for GitHub's release listing, 256 KiB for `SHA256SUMS` and its signature, and 256 MiB for a package. A larger response is stopped, any partial file is removed, and nothing is installed.
- `sessionFromSshArgs()` keeps writing a literal `"` as `"""`, which is how `QProcess::splitCommand()` reads it. A comment and round-trip tests now record that.

## 1.13.1 — 2026-12-27

### Fixed
- **macOS: drag selection stopped working after a multi-line right-click (or middle-click) paste.** Right-click and middle-click now paste when the button is released instead of when it is pressed. A multi-line paste opens the modal confirmation dialog, and opening it from the press, while the button was still down, made macOS keep that button's release from the terminal window. Qt's macOS plugin then still counted the button as held, so the next left press wasn't recorded as the start of a drag and Qt dropped the drag movements: dragging across a word selected nothing, while double-clicking it still highlighted the word (and the clipboard kept the earlier multi-line text). Linux was not affected. Also, buttons forwarded to a program that uses mouse reporting are forgotten when the program turns mouse reporting off or the view loses focus, so a lost release can't block drag selection.

## 1.13.0 — 2026-12-27

### Added
- **Arch Linux / Omarchy package.** Releases now include `zterminal-<ver>-1-x86_64.pkg.tar.zst`, built with `makepkg` from `packaging/arch/` in an Arch Linux container. It installs the same files as the `.deb` (`/usr/bin/zterminal`, `zt`, the askpass helper in `/usr/libexec/zterminal`, the desktop entry, icons and license) and depends on `qt6-base`, `qt6-serialport`, `libsodium` and `hicolor-icon-theme`. It is listed in `SHA256SUMS`, which is signed as before. Install it with `sudo pacman -U ./zterminal-<ver>-1-x86_64.pkg.tar.zst`.
- **In-app updates on Arch Linux.** On a Linux system with `/usr/bin/pacman` and no `/usr/bin/apt`, Help → Check for Updates downloads the `.pkg.tar.zst`, checks the minisign signature and SHA-256 exactly as on Debian/Ubuntu, and installs it with `/usr/bin/pkexec /usr/bin/pacman -U --noconfirm`. The same fallbacks apply when zterminal isn't running from `/usr/bin/zterminal`, when `pkexec` or `pacman` is missing, or when the password prompt is dismissed or the install fails; the fallback message then shows `sudo pacman -U`. CI builds, installs and checks the Arch package on every pull request.

## 1.12.0 — 2026-12-19

### Added
- **Programs can set the clipboard (OSC 52 write), if you allow it.** Copying in tmux or vim on a remote host can fill the local clipboard. Off by default: allow it per saved session (**Let programs set the clipboard (OSC 52)**) or for one tab (Session → **Let Programs Set the Clipboard**). Only the visible tab of the active window can change the clipboard, and the status bar says when it happens. Programs can never read or clear it. Control characters are removed, and text that isn't valid UTF-8 or is over 1 MiB is dropped. Import files can't turn it on, and exports leave it out.
- libvterm local patch 15 hands OSC 52 to zterminal's own decoder, because the bundled one loses the end of data split across reads.

### Tests
- `tst_terminal`: OSC 52 off by default, targets, padding, invalid input and queries, each split at every byte, and the size limit. `tst_view`: the tab setting, background tabs and saved sessions. `tst_sessions`: storage, export and import. The terminal fuzzer decodes OSC 52 too.

## 1.11.3 — 2026-12-19

### Security
- **Dependabot's action updates no longer merge themselves.** Minor and patch updates of the pinned GitHub Actions merged without review once CI passed. Those actions also run in the release jobs that build the packages, so a compromised update could have altered a package before it was signed. `dependabot-auto-merge.yml` is removed; every update now waits for review. The app itself is unchanged.

### Documentation
- README: "Current release" links to the latest GitHub Release instead of naming a version, which went stale with each release. `scripts/check-version.sh` no longer checks that line.

## 1.11.2 — 2026-12-19

### Security
- **No actions run next to the signing key.** The release workflow's publish job, which holds the minisign key, downloaded the packages with `actions/download-artifact`. Dependabot's minor and patch updates of that action merged without review, so a compromised version could have read the key. The job now uses the runner's own `gh run download` and no actions at all. The app itself is unchanged.

## 1.11.1 — 2026-12-18

### Security
- **Credential profile passwords are bound to approved targets.** A profile without a host scope used to send its password to whatever host a session named, so a mistyped host or an altered session file could send a shared password to the wrong server without a question. zterminal now asks before it first sends a profile's password to a new `user@host:port`, and remembers the answer in the vault (`profile/<uuid>/targets`). A matching host scope counts as approval. Automatic reconnects never ask; they leave the password to ssh's own prompt. Existing profiles start with the targets of the saved sessions that use them, at the first unlock after upgrading.
- **Imported port forwards stay on this computer.** Imported sessions may use `-L` and `-D` only with a bare port, `localhost`, `127.0.0.1` or `[::1]`. Addresses such as `0.0.0.0`, which would open the user's SSH session to the local network, and local Unix-socket listeners are refused.
- The import review warns about extra ssh options that turn on weak algorithms (CBC ciphers, MD5, SHA-1 key exchange, `ssh-rsa`, `ssh-dss`). They are still allowed for old network gear.

### Tests
- `tst_credprofiles`: target approval by host, port, user and `HostName` override, one-time migration that skips unreviewed imports, and the question before sending to a new or changed target.
- `tst_sessions`: loopback-only imported forwards and weak-algorithm warnings.

## 1.11.0 — 2026-12-18

### Added
- **Nested session folders:** optional `session/folder` metadata of any depth (for example `RegionA/Site01/Core`), normalized without leading, trailing or empty segments. The Sessions dialog shows saved sessions in a folder tree; sessions without a folder stay at the top level as a plain list, so small setups look as clean as before. Groups stay separate as flat multi-tab launch lists.
- **Live filter bar** above the tree matches folder path, session name, host and tags; matching folders expand while typing, and clearing the filter restores the expand/collapse state you had. **Expand all** / **Collapse all** buttons, multi-selection and drag-and-drop of one or more sessions onto a folder (or the top level) are included.
- **Folder colors:** an optional color from a curated muted palette (Slate, Blue, Teal, Green, Amber, Orange, Rose, Purple, or None) per folder, stored in `<config>/zterminal/folders.ini`. Terminal tabs can show a small dot in the session's folder color, inherited from the nearest colored parent folder; toggle it in Settings → Appearance (**Show folder color dot on tabs**, on by default).
- **Quick Connect** (`Ctrl+Shift+K`, File → Quick Connect…): a keyboard-first palette that fuzzy-matches folder path, session name, host and tags, shows folder and host context, lists recent sessions first when the query is empty, and connects on Enter.
- **Favorites, tags and recents:** optional `session/favorite` and `session/tags` per session. **Favorites** and **Recents** (the last 20 opened saved sessions) appear as sections at the top of the tree only when they contain sessions.
- **Folder and multi-selection actions** (right-click): Move to folder…, rename/move a folder and everything under it, bulk-assign credential profile, SSH username, jump host or tags (recursively for folders), set folder color, and **Open folder as tabs** (asks for confirmation when the folder holds more than 10 sessions).
- Session export writes `formatVersion: 2` with `folder`, `tags`, `favorite` and a `folderColors` map; `formatVersion: 1` files still import. Imported sessions stay unbound: stored passwords and credential profiles are cleared as before.
- Credential profile **folder scopes** are now checked against the session's folder.

### Changed
- **Clear Scrollback** moved from `Ctrl+Shift+K` to `Ctrl+Shift+X`, freeing `Ctrl+Shift+K` for Quick Connect.
- Saved sessions are read once into an in-memory index that is updated as sessions are saved, renamed or deleted, so opening and filtering the Sessions dialog stays fast with thousands of sessions.

### Tests
- `tst_sessionorg` (offscreen): folder/tag normalization and INI round-trip with older INIs, credential profile folder scope, folder color persistence and inheritance for tab dots, a 1,500-session index/search/tree benchmark, fuzzy Quick Connect and recents ordering, virtual sections, filter expand/restore and drag-and-drop, bulk edits, folder subtree rename, the folder open guard, and export `formatVersion: 2` round-trip with `formatVersion: 1` compatibility and import scrubbing.

## 1.10.0 — 2026-12-18

### Added
- **Shared Credential Profiles:** create named, reusable SSH credential profiles (for example, `Enterprise`) inside the encrypted password vault (`Settings → Password Vault → Credential Profiles…`, or **Manage…** in the Sessions dialog). Sessions reference a profile by its stable UUID (`ssh/credentialProfile` in the session INI — never a password or profile name), so rotating a profile's password once updates every referencing session immediately on next connect.
- Optional **default username** on a credential profile (used when the session's username is empty; an explicit session username always takes precedence) and optional **host-pattern** (comma- or space-separated wildcards checked against the effective SSH target, including `-o HostName=…`) and **folder** scopes. Out-of-scope or missing/deleted profile references safely fall back to SSH's interactive password prompt with a clear status message, and jump-host prompts never receive the profile password.
- Deleting a profile lists referencing sessions and offers **Delete & Clear References** or **Delete Profile Only** (sessions referencing a deleted profile show a **Profile missing** indicator in the Sessions dialog).
- Session export includes profile ID/name metadata only (never secrets); importing sessions clears credential profile references just like **Use stored password** so untrusted imports always arrive unbound.
- `vaultbind::reconcile()` exempts `profile/*` vault keys so shared profiles are never pruned as orphaned per-session secrets.

### Tests
- `tst_credprofiles` (offscreen): covers vault profile CRUD and lock/unlock persistence, `reconcile()` exemption alongside orphan pruning, session INI mutual exclusion and zero-secret storage, password rotation across referencing sessions, default username fallback and session username precedence, host/folder scope enforcement and mismatch fallback, jump-host isolation, missing/deleted profile fallback and reference clearing, import/export scrubbing, and UI dialogs.

## 1.9.1 — 2026-12-05

### Fixed
- Renaming a saved session now says which groups couldn't be updated (they still list the old name), instead of leaving them silently stale.
- If a rename can't remove the old session file and then can't remove the new copy either, the error says both sessions exist, instead of only that the rename failed.

### Tests
- Every test executable links `tests/TestEnvGuard.cpp`: a test binary started outside ctest (by hand, from a debugger or an IDE) now uses a fresh temporary `XDG_CONFIG_HOME` instead of the real `~/.config/zterminal`, which the tests overwrite and delete.
- `tst_sessionui` clears the groups directory between tests. A group left behind by the rename test made `deleteAlwaysAsks` wait on an unanswered question, so every run after the first in a build directory timed out.
- `tst_groups`: `renameSessionRef` reports a group it couldn't save, and the file on disk keeps the old name.

## 1.9.0 — 2026-12-05

### Added
- The Sessions dialog's Saved Sessions list has a right-click menu with **Rename**, **Duplicate** and **Delete**. F2 also starts a rename. Rename uses a small dialog, rejects empty, whitespace-only and already-used names (names are case-sensitive, like `SessionStore::contains` and `load`: "Foo" and "foo" are different sessions), and moves the session's stored vault password (and its binding) with the name. If the vault is unlocked the password is moved first, in one vault write; if that fails, the session file is left as it was. If the vault is locked, the rename is queued and applied on the next unlock, and only if the file rename clearly succeeded, so a failed re-key cannot leave a renamed session without its password. Group memberships are updated in place. **Delete** on the menu is the same confirmation and vault cleanup as the Delete button. **Duplicate** copies the session to "<name> copy" (then "<name> copy 2", …) and copies the vault password when the vault is unlocked; if the vault is locked, the copy does not claim a stored password.

### Tests
- `tst_sessions`: rename moves the INI file and the `session/name` inside it, including names with a slash; empty, whitespace-only, reserved and duplicate names are rejected.
- `tst_groups`: `renameSessionRef` updates every group membership, including repeats.
- `tst_vault`: `renameSecrets` / `copySecrets` move or copy keys in one write and refuse to overwrite; queued renames are applied on reconcile before pruning, skipped if the file rename did not stick, and chained queues compose.
- `tst_sessionui` (offscreen): rename carries the vault password and group memberships, rejects empty/reserved/taken names with a clear message, moves the password on unlock when the vault was locked, the context menu has Rename, Duplicate and Delete, Duplicate copies settings (and the password when unlocked; not when locked), and Delete still confirms.

## 1.8.1 — 2026-12-04

### Changed
- Pastes are limited to 65,536 characters (`PasteInfo::kMaxPasteChars`, counted in Unicode code points, so an emoji counts once). A longer paste is refused on every path (Edit → Paste, Paste Primary, the context menu, right-click, middle-click), single-line pastes included and whether or not the multi-line confirmation is on: nothing is sent, not even bracketed-paste markers, and a **Paste too large** warning gives the paste's size and the limit. The check comes before the multi-line confirmation. No new setting.
- The confirmation dialog therefore always shows the whole paste: the 1.8.0 display cap (about a million characters, with a "not shown" warning) is gone, as nothing is ever hidden now. Long rows still fold after 1,024 characters and stand-ins stay highlighted.

### Fixed
- The invisible-characters note in the dialog says they show as `\uNNNN` or, above U+FFFF (such as tag characters), `\UNNNNNNNN`; it named only `\uNNNN`.

### Documentation
- README "Copy and paste" describes the limit. American spelling ("color") in the 1.8.0 entry and a code comment.

### Tests
- `tst_safepaste`: exactly 65,536 characters over many lines is confirmed, shown in full and sent; a 65,536-character single row is folded, not cut; the limit counts code points (65,536 emoji pass, one more is refused); 65,537 characters, on one line or several, is refused on every path with the warning and nothing sent, with bracketed paste on and with the confirmation on or off. The tests for the old display cap are removed.
- `tst_view`: an over-limit paste emits `pasteRefused` before the paste guard is asked and sends nothing.

## 1.8.0 — 2026-12-04

### Changed
- The multi-line paste confirmation (**Paste N lines?**) now shows the whole text that will be pasted in its scrollable, read-only monospace view instead of the first 12 lines with long lines cut at 200 characters, so nothing can sit out of sight. The summary also gives the character count. Tab shows as ␉ and carriage return as ␍ (CRLF and lone CR each end a displayed line), the other control characters keep their Control Pictures symbols, C1 controls show as `\xNN` (they used to show as `<NN>`), and zero-width, bidirectional-override, line/paragraph separator and BOM characters, which paste as they are and were invisible, show as `\uNNNN` with a note. Display only: the text pasted is still the original, through the same bracketed-paste handling and control-character filter as before.
- The dialog puts the focus on **Cancel** when it opens (it used to land on the text view), so Escape and Enter cancel and only a click on **Paste**, Alt+P, or Space/Enter with the focus on Paste pastes.
- The dialog also makes visible the Unicode tag characters (U+E0000–E007F), which can spell a whole hidden ASCII message after an innocent-looking line ("ASCII smuggling"), plus variation selectors, Hangul and other fillers, the Mongolian vowel separator, the combining grapheme joiner and the interlinear annotation characters. Characters beyond the BMP show as `\UNNNNNNNN`.
- A very long paste no longer freezes the window while the dialog opens. A text view lays out a row at about 1 ms per thousand characters (and much slower when it mixes fonts, as letters and control symbols do), though only the rows in sight, so a few megabytes with no line breaks took from seconds to over a minute. Shown rows longer than 1,024 characters now continue on the next row after a highlighted ↪ (not a line break; nothing is hidden), and the view shows up to about a million characters, never cutting an escape, CRLF or surrogate pair in half; past that a bold warning says how many characters are left out, that all of them will still be pasted, and how many line breaks (commands that would run unseen) the part not shown contains. The counts and notes cover the whole text. Both worst cases measured (2M zero-width characters, and 1M letters alternating with control symbols, each on one line) open in under 0.2 s.
- Symbols and escape codes standing in for characters are highlighted (selection color, bold), so a real ESC or zero-width space reads differently from the same `␛` or `\u200b` typed out in the text.
- Internal: `PasteInfo` no longer builds the old cut-down preview, which nothing used (`preview`, `previewLines` and the `analyze()` limits are gone), and `visualizeForView()` returns the shown text, the count shown, the stand-in spans and the folds together.
- Clearer notes: control characters are "removed before sending" (the note no longer says "except tab", which read as if tabs were among them); when the paste has tabs, a note says they are sent as tabs and, without bracketed paste, that a shell may take each as a completion request; invisible characters are "sent as they are".
- Preferences label for the setting is **Confirm before pasting multiple lines** (it said "Ask before pasting text with more than one line"); the key (`clipboard/confirmMultilinePaste`) and the default (on) are unchanged.

### Tests
- `tst_pasteguard`: line-break detection (LF, CR, CRLF, a trailing newline, one line, empty), character counts, the full-text visualization of tab, CR, ESC, C0, DEL, C1 and invisible characters (tag characters, variation selectors and fillers included), the display limit (escapes, CRLF and surrogate pairs never split), folding of long rows, and the stand-in spans the view highlights.
- `tst_safepaste` (offscreen): the dialog shows all lines with controls visible and the counts; a 2-million-character single-line paste opens capped and folded, with the warning and full counts, and one at the limit is shown whole with no warning; real stand-ins are highlighted and the same text typed out is not; the tab, control and invisible notes; a million alternating stand-ins on one line; Cancel is the default and focused, and Enter and Escape cancel; Paste needs explicit activation; a confirmed paste sends the original bytes with bracketed paste on and off and a cancel sends nothing; every paste path (Edit menu, context menu, right-click, middle-click on CLIPBOARD and PRIMARY, Paste Primary) is gated and a single line goes straight through; the Preferences label.
- `tst_view`: every `TerminalView` paste route calls the paste guard with the exact text, and a refusal sends nothing.

## 1.7.8 — 2026-12-02

### Documentation
- README "Current release" names 1.7.8 (it still said 1.7.6).

## 1.7.7 — 2026-11-29

### Fixed
- `zterminal --help` names the directories saved sessions and groups are really in, taken from the stores themselves: `~/Library/Preferences/zterminal/sessions/` and `…/groups/` on macOS (it said `~/.config/zterminal/…` there), `~/.config/zterminal/…` on Linux, or under `$XDG_CONFIG_HOME` when that is set. Closes `SPEC.md` §14 open question 4. New test `tst_groups::usageNamesRealStoreDirectories`.

### Documentation
- README "Current release" names 1.7.6, the newest published release (it still said 1.7.4, which `scripts/check-version.sh` rejects once the `v1.7.6` tag is fetched); 1.7.5 was never tagged and shipped in 1.7.6.

## 1.7.6 — 2026-11-19

### CI
- New job **Version increase** in `ci.yml` (`scripts/check-version-increase.sh`): a pull request fails unless its `project(zterminal VERSION …)` in `CMakeLists.txt` is greater than the base branch's, so the every-PR version bump is enforced rather than a convention. Pull requests only (pushes to `main`, manual runs and tag builds are unaffected); Dependabot's PRs are exempt.
- README "Version bumps", `SPEC.md` §11/§12 and `docs/HARDENING.md` describe the job: pull requests only, Dependabot exempt, not a required status check.

## 1.7.5 — 2026-11-19

### Documentation
- `SPEC.md`: a specification of the project for repeatable configuration and builds: scope and non-goals (no split panes), architecture and modules, libvterm vendoring and its 14 local patches, toolchain and dependency versions per platform (declared and as observed in CI), configure/build/test commands, packaging, minisign signing and the release workflow with its protected `release` environment, the in-app updater, config files, CI and Dependabot, versioning rules, and a list of open questions.
- File locations on macOS documented correctly: `zterminal.ini` is in `~/.config/zterminal/`, while sessions, groups, the vault, `update-state.ini` and custom themes are in `~/Library/Preferences/zterminal/` (Qt's generic config location on macOS), not `~/Library/Application Support`. New README section "Files"; comments in `core/ConfigPaths.hpp` and the stores corrected.
- Changelog dating convention stated in `SPEC.md` and `docs/RELEASING.md`: a PR dates its own heading, and the date isn't changed at release time.
- Dependabot PRs are exempt from the every-PR version bump. `docs/HARDENING.md` lists the six required CI jobs (it said five). README and the libvterm `CMakeLists.txt` comment say fourteen local libvterm patches.
- README: "Current release" names 1.7.4; links `SPEC.md`.

## 1.7.4 — 2026-11-17

### Fixed
- Faint text (SGR 2, "dim") is now rendered. libvterm dropped SGR 2, so faint text came out at full brightness, while programs that fall back to ANSI colours for "subtle" text (Claude Code diff context lines, code inside diffs, secondary output) used ANSI black or a dark 256-colour grey that was nearly invisible on a black background (Boilermakers ANSI black `#262626` on `#000000` is 1.4:1).
  - Faint text is the foreground blended toward the cell's actual background, keeping 66 % of the foreground, and is then held to at least a **3:1** contrast ratio (WCAG 2) against that background, moved away from it (lighter on dark themes, darker on light ones) only as far as needed. A dark 256-colour or truecolor foreground with faint stays readable; with reverse video the swapped colours are dimmed; bold + faint gives a bold, dimmed glyph; SGR 22 and SGR 0 end faint. Faint is kept in scrollback.
  - A 16/256-palette foreground below 1.5:1 against the theme's default background (e.g. ANSI black or grey 235 on black) is raised to 3:1. Every other colour, explicit foreground/background pairs (such as text hidden on purpose) and truecolor render exactly as before.
- Bundled libvterm: local patch 14 adds the faint attribute (`VTERM_ATTR_DIM`, `VTermScreenCellAttrs.dim`); see `third_party/libvterm/README.zterminal.md`.

## 1.7.3 — 2026-11-10

### Fixed
- Sessions dialog: **Save** asks before it replaces a saved session other than the one the form was loaded from. Selecting a row only copies its name into the form, so Save used to overwrite that session with whatever settings were on screen, without a question (File → Save Session already asked).
- Sessions dialog: **Delete** always asks first, and says when the session's stored password goes with it. It used to ask only when the session was in a group.
- Sessions dialog: **Open** on a named session whose settings differ from the saved file (or that isn't saved yet) asks *Save and Open* / *Open Without Saving* / *Cancel*. It used to open a one-off session without saying so: no stored password, automatic logging, auto-reconnect or appearance settings, and for serial only the device and baud rate.

## 1.7.2 — 2026-11-02

First release since 1.6.5; it ships everything in 1.6.6–1.7.1. The `v1.7.1` tag exists but its release build stopped at the version check (undated changelog heading), so nothing was published for it.

### Fixed
- Tests: `tst_vaultui` `unlockKeepsUiResponsive` / `changePasswordOffUiThread` no longer count 10 ms timer ticks, which macOS timer coalescing on CI runners can bunch up (9 of an expected ≥10 on macOS arm64). They now use a precise timer and assert the longest gap between event-loop ticks stays well under the simulated KDF delay, which is what a frozen UI would violate.
- Changelog headings for 1.6.6–1.7.1 are dated so the release version check passes.

## 1.7.1 — 2026-11-02 (not released separately; shipped in 1.7.2)

### Fixed
- Creating, unlocking and changing the master password of the vault no longer freeze the window for the ~0.5–1 s Argon2 derivation: the work runs on a scratch `Vault` in a worker thread while the UI keeps painting (the dialog is disabled meanwhile), and the shared vault adopts the result on the UI thread (`Vault::adopt`).

## 1.7.0 — 2026-11-02 (not released separately; shipped in 1.7.2)

### Added
- Input method support (IBus, Fcitx, macOS input sources): `inputMethodEvent` sends committed text to the session as UTF-8, the preedit (composition) is drawn underlined at the cursor with its caret, and `inputMethodQuery` reports the cursor cell (after the composition) so the candidate window follows the cursor; it is updated whenever the cursor moves.

## 1.6.12 — unreleased

### Fixed
- Restarting after an update now reopens every window with all of its tabs (and the tab that was current), not just each window's current tab. The old process writes a private (0600) restore file that the new one reads once and deletes (`zterminal --restore FILE`, internal); only local-shell, saved-session, ssh, serial and command tabs are restored.

## 1.6.11 — unreleased

### Fixed

- Process hardening: zterminal sets only its own soft core-dump limit to 0 and
  leaves the hard limit alone; shells and programs started in a tab get the
  original limit back, so `ulimit -c unlimited` works in them again. zterminal
  itself still writes no core dumps (and stays non-dumpable on Linux).

## 1.6.10 — unreleased

### Fixed

- Bell: at most one beep per 250 ms per tab, so a program printing BEL in a
  loop no longer floods the desktop's sound system.
- Serial errors shown in the session banner are HTML-escaped (the banner is
  rich text).
- Vault: a write (create, set/remove a secret, change password) is refused with
  an error when the vault's lock file can't be opened or locked, instead of
  going ahead without the lock.
- Session logs: a failed write (disk full, file size limit) stops logging and
  says why in the session banner instead of being silently ignored.

## 1.6.9 — 2026-11-02 (not released separately; shipped in 1.7.2)

### Fixed

- Scrolling: small trackpad movements add up instead of being dropped (each
  delta under one wheel notch used to be ignored). Pixel deltas are used when
  the platform sends them (one cell height = one line); a mouse notch still
  scrolls 3 lines.

## 1.6.8 — 2026-11-02 (not released separately; shipped in 1.7.2)

### Fixed

- PTY: at most 256 KiB of child output is read per event-loop pass, so a
  flood (`yes`, `cat` of a huge file) no longer freezes the window or other tabs.
- PTY: input queued for a child that isn't reading is capped at 8 MiB; more is
  dropped with a banner instead of growing memory without limit.
- PTY: reaping the child after its terminal closes no longer blocks the UI
  (`waitpid(WNOHANG)` polled by a timer) when the child keeps running.

## 1.6.7 — 2026-11-02 (not released separately; shipped in 1.7.2)

### Changed

- Release workflow: the publish job (the only one that reads the minisign
  signing secrets) runs in the protected `release` environment, which needs a
  reviewer's approval and accepts only `v*` tags. docs/RELEASING.md now keeps
  the signing secrets in that environment rather than repository-wide.
- Dependabot waits 7 days (`cooldown`) after an action version is published
  before proposing it, so the auto-merged minor/patch updates are never brand new.

## 1.6.6 — 2026-11-02 (not released separately; shipped in 1.7.2)

### Changed

- ssh option parsing: one shared parser (used for the session dialog, `zt ssh`
  and import) built from ssh's complete option table; an unknown option letter
  is refused instead of passed through.
- Session import: an imported session's extra ssh arguments are checked
  against a short allowlist of options and `-o` keywords with plain values,
  one option per argument. Anything else is listed as refused in the import
  review. Sessions you create or edit yourself are unaffected.

## 1.6.5 — 2026-10-31

### Changed

- Stored-password path: `SessionWidget::storedPasswordBindingOk` takes the
  `const SessionConfig &` its callers already checked (`prepareStoredPasswordFor`,
  `sendStoredLogin`) instead of dereferencing `m_saved` itself, and clang-tidy's
  `bugprone-unchecked-optional-access` is enabled again. No behaviour change.

## 1.6.4 — unreleased (never released separately; shipped in 1.6.5)

### Security

- Updater: the minisign trusted comment of `SHA256SUMS.minisig` must be exactly
  `zterminal <tag> SHA256SUMS` for the release being installed (the release workflow
  signs that text), so a validly signed `SHA256SUMS` from another release can't be
  replayed; anything else fails closed before the package is fetched.
- Updater: release assets are downloaded only from
  `https://github.com/sbj-ee/zterminal/releases/download/<tag>/<name>`, and a redirect
  is followed only to `https` on GitHub's release-asset hosts
  (`release-assets.githubusercontent.com`, `objects.githubusercontent.com`).

## 1.6.3 — unreleased (never released separately; shipped in 1.6.5)

### Fixed

- Version drift in the docs: the README header, title example and "Status and known
  gaps" now name the current version and release, the CHANGELOG headings of released
  versions carry their release dates, and the CI/release workflow comments name the
  `macos-15` runner.

### Added

- `scripts/check-version.sh`: CI fails when the `CMakeLists.txt` version, the top
  CHANGELOG heading and the README header disagree; on a tag build the release
  workflow also requires the tag to be `v$VERSION` and the top heading to be dated.

## 1.6.2 — 2026-10-31

### Changed

- CI and release macOS builds moved from the `macos-14` to the `macos-15` runner image,
  which GitHub retires on November 2, 2026.

### Fixed

- macOS packaging: Homebrew Qt 6.12's `macdeployqt` no longer writes
  `Contents/Resources/qt.conf`, so the `.dmg` build now writes it itself
  (`[Paths] Plugins = PlugIns`) when missing, keeping bundled plugins found at runtime.

## 1.6.1 — 2026-10-30

- **Fix (macOS): crash when unlocking the vault.** Opening a session with a
  stored password (or creating the vault / changing the master password)
  crashed with `EXC_BREAKPOINT` (pointer-authentication trap) on macOS 27 with
  Qt 6.11.1. The busy cursor shown during unlock goes through Qt's Cocoa
  cursor conversion (`QImage::toCGImage`), which in Qt 6.11.0/6.11.1 passes a
  dangling colour space to `CGImageCreate` (QTBUG-147602, fixed in Qt 6.11.2).
  The vault dialogs no longer set an override cursor on macOS; on Linux the
  wait cursor is unchanged and always restored by an RAII guard.
- Tests: `tst_vaultui` checks the override-cursor stack is empty after unlock.

## 1.6.0 — 2026-10-17

- **Session groups.** A group is an ordered list of saved-session names that
  opens as tabs in a new window (or this one): File → Open Group, File → Manage
  Groups…, Open Group by Name (Ctrl+Shift+P), `zterminal --group NAME` / `-g`,
  `--list-groups`, `--check-group`, and `zt --group`. One vault unlock for the
  whole group, staggered unattended starts (no dialog per tab), missing or
  unreviewed members skipped with one summary. Groups are stored in
  `~/.config/zterminal/groups/` (older versions ignore them); no per-member
  overrides, nesting, sidebar, splits or export yet.
- Session → Reconnect All Disconnected.
- Tabs that are waiting for a password or a host-key answer are marked `? ` and
  counted in the status bar.
- Deleting a saved session that groups use offers to remove it from them.
- Fix: a tab started in the background (a group's tabs, or any future
  background open) began with a 1×9 terminal because a never-shown view keeps
  Qt's default size; it now starts at the window's terminal size.
- Tests: `tst_groups`, `tst_groupui` (both required to run, not skip, in CI).

## 1.5.1 — unreleased (never released; shipped in 1.6.0)

- Documentation only: README expanded (what zterminal is, install and release
  verification with minisign, status and known gaps, tests and CI, security
  notes, version-bump rule). Added this changelog.
- Version bump rule: every pull request now bumps the version.

## 1.5.0 — 2026-10-10

- Vault: no idle timeout by default (one unlock lasts for the run); the status
  bar shows the lock state (open padlock with ∞, or the timeout). The 15 minutes
  that 1.4.0 and earlier saved as their default are dropped once on upgrade.

## 1.4.0 — 2026-10-08

- Report focus in/out (mode 1004).
- macOS: Cmd+C copies and Cmd+V pastes.
- CI: warnings as errors, clang-tidy job, nightly fuzzing with a persistent
  corpus, run-by-hand workflow, Dependabot minor/patch updates merge once CI
  passes.
- Docs: PLAN.md status corrected, SECURITY.md added, stale README install
  commands fixed.

## 1.3.2 — 2026-10-07

- Theme editor: Qt's own colour picker opens on the editor, non-blocking.

## 1.3.1 — 2026-10-06

- Fix macOS launch crash in 1.3.0 (ad-hoc signature with hardened runtime: Team
  ID mismatch).

## 1.3.0 — 2026-10-06

- Security hardening batch: session import review and refusal of dangerous ssh
  options; vault passwords bound to their target; askpass answers only the
  target's own prompt; process and memory hardening; control characters
  stripped from pastes and program titles sanitized.
- Updates: minisign-signed `SHA256SUMS`; release public key embedded
  (`32960BBA77B36F1F`); hardened install step.
- Least-privilege release workflow, pinned actions, provenance, hardening
  flags, ASan/UBSan and fuzz CI.

## 1.2.0 — 2026-10-06

- Theme editor and custom themes in a `*.ztheme.json` format shared with zmail.
- Brand colour schemes Boilermakers, Badgers and Packers (developed as 1.1.0,
  released together with 1.2.0; there is no `v1.1.0` tag).
- README Themes section, per-theme screenshots.

## 1.0.0 — 2026-10-05

First full release for Linux amd64 and macOS Apple Silicon: local shell, SSH and
serial sessions in tabs; encrypted password vault; session logging, safe paste,
Find, SSH keepalive and reconnect; export/import of saved sessions as JSON;
Zorro-Z icon and blinking vertical-bar cursor; in-app updates (SHA-256 checked
until 1.3.0). Preceded by the pre-release tags `v0.10.0-macos.1` to
`v0.10.0-macos.5` (macOS bring-up).
