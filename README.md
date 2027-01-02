# zterminal

<img src="assets/icons/zterminal-256.png" alt="zterminal icon" width="128" height="128" align="right">

A PuTTY-like terminal emulator for **Linux (amd64)** and **macOS Apple Silicon**,
built with C++20, Qt 6 Widgets, and
[libvterm](https://www.leonerd.org.uk/code/libvterm/).

**1.14.2** — local shell, SSH, and serial sessions with tabs, an encrypted password
vault, session logging, safe paste, Find, keepalive/reconnect, signed in-app
updates, and brand color themes with a theme editor. The version is shown in
the window title (`zterminal 1.14.2 — <session>`), in Help → About and by
`zterminal --version`. Release history: [CHANGELOG.md](CHANGELOG.md). Design
notes: [docs/PLAN.md](docs/PLAN.md). Build and release specification:
[SPEC.md](SPEC.md).

zterminal is a classic PuTTY-style terminal: a menu bar, a session dialog with
saved sessions, one session per tab, and PuTTY/X11 mouse behavior (select to
copy, right-click to paste). It runs your local shell, or uses the system
`ssh` (no shell, validated arguments) or a serial port. It does not implement
SSH itself.

![zterminal running a color test, with a selection highlighted](docs/screenshot.png)

## Features

- **Local / SSH / serial sessions** in tabs. Local shell runs `$SHELL` with
  `TERM=xterm-256color` and `COLORTERM=truecolor`. SSH uses the system `ssh` with a
  validated argv (no shell). Serial uses QSerialPort (9600 8N1 by default).
- **xterm-style emulation** via libvterm: 16 / 256 / truecolor, bold, faint, italic,
  underline, reverse, strike, alternate screen, wide characters, bracketed paste,
  mouse modes 1000/1002/1003/1006, and focus reporting (1004).
- **Color schemes:** xterm, PuTTY, Solarized Dark, and the brand themes
  **Boilermakers** (Purdue gold on black), **Badgers** (white on UW black, Badger
  Red accents) and **Packers** (white on Packers green, gold accents). Pick one in
  Settings → Preferences, View → Color Scheme, or the session dialog per saved
  session. The brand palette is shared with [zmail](https://github.com/sbj-ee/zmail):
  see [docs/THEMES.md](docs/THEMES.md) and the
  [screenshots](#themes).
- **Theme editor** (Settings → Theme Editor…, or the bottom of View → Color Scheme):
  duplicate any scheme (brand ones too), edit the palette roles, the 16 ANSI
  colors, cursor/selection colors, cursor style and blink, and optionally the
  terminal font and size, with a live preview. Save, rename, delete, apply,
  import and export. Custom themes are `*.ztheme.json` files in
  `~/.config/zterminal/themes/` (macOS: `~/Library/Preferences/zterminal/themes/`,
  see [Files](#files)) (format shared with zmail, see
  [docs/THEMES.md](docs/THEMES.md#theme-files-custom-themes)); zmail's themes in
  `~/.config/zmail/themes/` are listed read-only, with the ANSI colors derived.
- **Blinking vertical-bar cursor** by default; programs can still change the shape
  and blink via terminal sequences (DECSCUSR / libvterm cursor props).
- **Scrollback:** 100,000 lines per tab by default (or Unlimited in Preferences),
  zlib-compressed; wheel, scroll bar, and Shift+PgUp/PgDn/Home/End.
- **Input methods:** IBus/Fcitx/macOS input sources (CJK, emoji, dead keys):
  the composition is drawn underlined at the cursor, the candidate window
  follows the cursor, and committed text is sent as UTF-8.
- **Mouse (PuTTY/X11 style):** left-drag selects (release copies to PRIMARY and
  CLIPBOARD); double-click word / triple-click line; right-click pastes CLIPBOARD;
  Ctrl+right-click opens the menu; middle-click is configurable. Hold **Shift** to
  select or paste when a program has grabbed the mouse.
- **Session groups:** an ordered list of saved sessions that opens as tabs
  (File → Open Group, Ctrl+Shift+P, `zt --group NAME`). See
  [Session groups](#session-groups).
- **App shortcuts** use Ctrl+Shift+… (Copy Ctrl+Shift+C, Paste Ctrl+Shift+V, …)
  plus F11 and Shift+Insert, so plain Ctrl+C / Ctrl+W and the F-keys still reach
  the program. On macOS, ⌘C and ⌘V copy and paste as well.
- **Saved sessions** (File → New / Open / Save Session): local, SSH, or serial.
  Right-click a saved session in the Sessions dialog to **Rename**, **Duplicate**,
  or **Delete** it (F2 also renames). Rename carries the stored vault password
  and group memberships with the new name.
  Session INI files never store passwords. **Export / Import Sessions**
  (File menu or the session dialog) writes re-importable JSON
  (`format: zterminal-sessions`); vault passwords are never included — only a
  `passwordStored` flag for SSH, which import ignores. See
  [Importing sessions](#importing-sessions).
- **Password vault:** optional, Argon2id + XChaCha20-Poly1305 (libsodium) in
  `~/.config/zterminal/vault.bin` (macOS: `~/Library/Preferences/zterminal/`). Per SSH session, “Use stored password” answers
  ssh’s first password prompt via `SSH_ASKPASS`; per serial session,
  Session → Send Stored Login. See [Password vault](#password-vault).
- **Session logging:** Session → Start/Stop Logging (Ctrl+Shift+G) or automatic
  per saved session; red **● REC** while logging. See [Session logs](#session-logs).
- **Safe paste:** a paste with any line break asks first: the whole text in a
  scrollable monospace view with tabs, CR, ESC and other control or invisible
  characters made visible, the line and character counts, Cancel as the default
  (Escape and Enter cancel; **Paste** needs a click or, on Linux, Alt+P), and “don’t ask
  again for this session”. Turn it off in Preferences → **Confirm before pasting
  multiple lines**. Copies are plain text with trailing whitespace trimmed.
- **Find** (Ctrl+Shift+F): search the current tab’s scrollback + screen; case,
  regex, wrap; all matches highlighted with a count.
- **Keepalive / reconnect:** SSH keepalives (30 s × 3 by default, per session).
  On drop (ssh error or unplugged serial), the tab shows a Reconnect banner and
  keeps scrollback; optional auto-reconnect with backoff. A clean `exit` never
  reconnects.
- **Updates:** Help → Check for Updates, plus a quiet startup check at most once
  a day. On a newer GitHub Release: Install / Later / Skip.
  Nothing is installed unless `SHA256SUMS` carries a valid minisign signature
  (`SHA256SUMS.minisig`) from the release key built into the app, and the
  package matches it.
  - **Linux (Debian/Ubuntu):** downloads `SHA256SUMS` + `.minisig`, then
    `zterminal_<ver>_amd64.deb`; runs `/usr/bin/pkexec /usr/bin/apt install`
    on a re-verified private copy, offers restart; the restart reopens every window with all of its tabs.
  - **Linux (Arch Linux / Omarchy):** when `/usr/bin/pacman` is present and
    `/usr/bin/apt` is not, downloads the same signed `SHA256SUMS` and
    `zterminal-<ver>-1-x86_64.pkg.tar.zst`, checks them the same way, and runs
    `/usr/bin/pkexec /usr/bin/pacman -U --noconfirm` on a re-verified private
    copy. The same fallbacks apply: a copy not running from
    `/usr/bin/zterminal` (for example `~/.local/bin/zterminal`), missing
    `pkexec` or `pacman`, a dismissed password prompt, or a failed install
    keeps the verified package and shows `sudo pacman -U <package>`.
  - **macOS:** same checks for `zterminal-<ver>-Darwin.dmg`, then replaces the
    installed `zterminal.app` in place and offers **Restart Now** or **Later**;
    the restart reopens every window with all of its tabs. The previous copy is
    kept until the new version starts and is restored if the new version can't
    be started. If the install location isn't writable, zterminal is running
    from a disk image or a temporary (translocated) copy, or the replacement
    fails, the updater opens the disk image for a drag-to-Applications install.
  - **Upgrading from 1.0.x:** 1.0.x only checks SHA-256, so install the first
    signed release by hand once (verify it as below); updates after that are
    signature-checked.
- **Zorro-Z app icon** (terminal window + Z) on Linux hicolor icons and in the
  macOS `.app` bundle (`zterminal.icns`).

## Themes

The Boilermakers, Badgers and Packers color schemes (offline sample session):

| Boilermakers | Badgers | Packers |
|---|---|---|
| ![zterminal in the Boilermakers theme](docs/screenshots/zterminal-boilermakers.png) | ![zterminal in the Badgers theme](docs/screenshots/zterminal-badgers.png) | ![zterminal in the Packers theme](docs/screenshots/zterminal-packers.png) |

The Theme Editor (Settings → Theme Editor…) editing a custom theme, with the
palette roles, the 16 ANSI colors, cursor and font settings and a live
preview:

![The Theme Editor with a custom theme (Badgers Night) and its live preview](docs/screenshots/theme-editor.png)

**Shared with zmail.** The themes work the same way in both apps.
Boilermakers, Badgers and Packers are built into zterminal and
[zmail](https://github.com/sbj-ee/zmail) with the same palette, and custom
themes move between them as `*.ztheme.json` files: **Export…** in one app's
Theme Editor writes `<name>.ztheme.json`, and **Import…** in the other app's
editor copies it into that app's themes folder. If both apps run under the
same user, each one also lists the other's custom themes read-only without
importing. A theme made in zmail has no terminal colors, so zterminal derives
the ANSI colors from its palette; zmail keeps but ignores a zterminal theme's
terminal block. The format, the file locations and how missing colors are
filled in are in [docs/THEMES.md](docs/THEMES.md).

![The Boilermakers, Badgers and Packers themes in zmail (top) and zterminal (bottom)](docs/brand-themes.png)

## Platforms

| | Linux (Debian/Ubuntu) | Linux (Arch / Omarchy) | macOS |
|---|---|---|---|
| Package | `zterminal_<ver>_amd64.deb` | `zterminal-<ver>-1-x86_64.pkg.tar.zst` | `zterminal-<ver>-Darwin.dmg` (Apple Silicon / arm64, macOS 14+) |
| Signing | distro packages | distro packages | Developer ID signed and notarized by Apple |
| Notes | needs `dialout` for serial | needs `uucp` for serial | Local Network permission prompt; local shell starts in `$HOME` as a **login** shell (Homebrew on PATH); Ctrl-C works |

## Install

Download the assets for [the latest release](https://github.com/sbj-ee/zterminal/releases/latest)
(`zterminal_<ver>_amd64.deb`, `zterminal-<ver>-1-x86_64.pkg.tar.zst` or
`zterminal-<ver>-Darwin.dmg`, plus `SHA256SUMS`
and, from the first signed release on, `SHA256SUMS.minisig`).

```sh
# Verify the signature with the release public key, then the package
minisign -Vm SHA256SUMS -P RWQfb7N3uguWMhJ7jsE/Z0hZ7pDWHQ9OEeWSBTlN/R5bxQ8HWSMxp/l9
sha256sum -c --ignore-missing SHA256SUMS          # Linux
shasum -a 256 -c --ignore-missing SHA256SUMS      # macOS
```

**Linux:**

```sh
sudo apt install ./zterminal_*_amd64.deb
# Serial consoles: sudo usermod -aG dialout $USER   # then log out and back in
```

**Arch Linux / Omarchy:**

```sh
sudo pacman -U ./zterminal-*-1-x86_64.pkg.tar.zst
# Serial consoles: sudo usermod -aG uucp $USER      # then log out and back in
```

**macOS:** open the `.dmg` and drag **zterminal** to Applications. Starting with
1.14.1, release DMGs and the zterminal app are signed with an Apple Developer ID
and notarized by Apple, so the app opens normally. Allow Local Network access
when prompted if you use SSH / LAN tools from a local shell.

macOS releases before 1.14.1, and local builds, are ad-hoc signed and not
notarized. For those, right-click **zterminal** and choose **Open**, or use
System Settings → Privacy & Security → **Open Anyway**.

### Verifying a release

Every release carries `SHA256SUMS` and `SHA256SUMS.minisig`, a
[minisign](https://jedisct1.github.io/minisign/) signature made in CI by the
release workflow. The public key is compiled into the app
(`core/UpdateSigningKey.cpp`, which the in-app updater checks) and repeated in
[docs/RELEASING.md](docs/RELEASING.md). Key ID `32960BBA77B36F1F`:

```
RWQfb7N3uguWMhJ7jsE/Z0hZ7pDWHQ9OEeWSBTlN/R5bxQ8HWSMxp/l9
```

To check a download by hand (`minisign` is `brew install minisign` or
`sudo apt install minisign`):

```sh
minisign -Vm SHA256SUMS -P RWQfb7N3uguWMhJ7jsE/Z0hZ7pDWHQ9OEeWSBTlN/R5bxQ8HWSMxp/l9
sha256sum -c --ignore-missing SHA256SUMS          # Linux
shasum -a 256 -c --ignore-missing SHA256SUMS      # macOS
```

The first command proves `SHA256SUMS` was signed by the release key; the
second proves your package matches it. The trusted comment it prints must be
`zterminal vX.Y.Z SHA256SUMS` for the release you downloaded; the in-app
updater (from 1.6.4) refuses any other, and downloads only from
`github.com/sbj-ee/zterminal/releases/download/vX.Y.Z/` (following redirects
only to GitHub's release-asset hosts). Releases before 1.3.0 are not signed
(see "Upgrading from 1.0.x" above).

Starting with 1.14.1, macOS releases are also signed with an Apple Developer ID
and notarized by Apple. To check the downloaded DMG, run:

```sh
codesign --verify --verbose=2 zterminal-*-Darwin.dmg
xcrun stapler validate zterminal-*-Darwin.dmg
spctl -a -t open --context context:primary-signature -vv zterminal-*-Darwin.dmg
```

## Usage

```sh
zt                      # local shell (Linux: detaches from your prompt)
zt core-sw1             # open a saved session (quote names with spaces)
zt --list-sessions
zt --group lab          # open a saved group: its sessions as tabs in one window
zt --list-groups
zt ssh user@host        # ad-hoc SSH (all ssh args pass through)
zt serial /dev/ttyUSB0  # ad-hoc serial at 9600 8N1 (or: zt serial /dev/ttyACM0 115200)
zt -e htop
zt --version
```

On macOS the GUI app is `zterminal.app`; the same flags work when launching the
binary inside the bundle. Saved sessions live in `~/.config/zterminal/sessions/`
(macOS: `~/Library/Preferences/zterminal/sessions/`; see [Files](#files)), one
INI per session with owner-only permissions. An SSH example:

```ini
[session]
name=core-sw1
type=ssh

[ssh]
host=10.0.0.1
user=admin
port=22
keyFile=~/.ssh/id_lab
jumpHost=sbj@vertex
extraArgs=-o ServerAliveInterval=30
```

Host, user and jump host are validated (no leading `-`, no spaces or shell
characters); the host always follows `--` on the ssh argv. `authFromVault=true`
is the only password-related flag ever written to the session file.

## Session groups

A **group** is a named, ordered list of saved sessions that opens together as
tabs, e.g. `lab` = `core-sw1`, `edge-sw2`, `build box`. Members are *references
by session name*, not copies: edit a session and every group that lists it sees
the change, and its stored vault password keeps working (the vault is keyed by
session name too). Groups live in `~/.config/zterminal/groups/` (macOS:
`~/Library/Preferences/zterminal/groups/`) (one INI per
group, owner-only permissions, never a password), a different directory from the
sessions, so zterminal 1.5.0 and older simply ignore them.

- **Make one:** File → Manage Groups… Pick or create a group, **Add Session…**
  (multi-select), reorder by drag and drop or **Move Up / Down**, **Remove**,
  then **Save**. Settings per group: *Open in* (a new window, or this window),
  *Start each session after* (stagger, 250 ms by default, 0–5000), and *Focus
  tab* (which member has the focus once the group is open).
- **Open one:** File → Open Group → *name*; **Ctrl+Shift+P** (File → Open Group
  by Name…) shows a small filter-as-you-type list, Enter opens the group;
  `zt --group lab` (or `-g lab`) from a shell. `zterminal --list-groups` and
  `--check-group NAME` are the scripting helpers.
- **What happens:** the first session opens at once and the others follow a
  stagger apart, each in the background so only the focus tab takes the focus.
  If any member uses a stored password the vault is unlocked **once**, before the
  first tab (cancel it and the tabs still open; ssh asks in each one). Members
  start *unattended*: no stack of unlock or "stored password belongs to another
  target" dialogs, ssh's own password and host-key questions stay in their tabs.
  A tab that is waiting for one is marked **? name** and the status bar counts
  them ("? 3 tabs waiting for input"). Tabs are independent: one that fails to
  connect shows its own banner and the rest carry on; Session → **Reconnect All
  Disconnected** retries every dropped tab (one unlock).
- **Missing members:** a session that was deleted, was imported and not reviewed
  yet, or no longer validates is skipped, and one message says which ("Opened 7
  of 8; skipped: build box (missing)"). Deleting a session that groups use asks
  "Used in groups: lab, edge. Remove it from them too?".
- **Opening the same group twice** opens it twice.

![Manage Groups dialog with the group "lab"](docs/screenshots/groups-manage.png)
![A window opened from the group "lab": four tabs](docs/screenshots/groups-window.png)

```ini
[group]
name=lab
version=1
openIn=newWindow
staggerMs=250
focusIndex=0

[member]
1\session=core-sw1
2\session=build box
size=2
```

## Importing sessions

An import file is treated as untrusted input:

- **Review first.** Every session in the file is listed with its real target,
  jump host, extra ssh options and other non-default settings, and which
  saved sessions it would replace. Nothing is written until you press
  **Import**. Sessions imported without that review (only possible through the
  API) are marked unapproved and won't launch until you open them in the
  session dialog and press **Save**.
- **Allowed options.** An imported session's extra ssh arguments must each be
  a single option from a short allowlist: `-4 -6 -C -q -v -x -k -t -T`,
  `-p port`, `-l user`, `-J jump`, `-c`, `-m`, `-e`, `-b`, `-L`, `-D`, and `-o`
  with one of these keywords: `ServerAliveInterval`, `ServerAliveCountMax`,
  `ConnectTimeout`, `ConnectionAttempts`, `Compression`, `TCPKeepAlive`,
  `AddressFamily`, `LogLevel`, `Ciphers`, `MACs`, `KexAlgorithms`,
  `HostKeyAlgorithms`, `PubkeyAcceptedAlgorithms`, `CASignatureAlgorithms`,
  `PreferredAuthentications`, the `*Authentication` switches, `IdentitiesOnly`,
  `NumberOfPasswordPrompts`, `BatchMode`, `RequestTTY`, `EscapeChar`, `IPQoS`,
  `RekeyLimit`, `VisualHostKey`, `CheckHostIP`, `ExitOnForwardFailure`,
  `FingerprintHash`, `Port`, `User`, `ProxyJump`, `StrictHostKeyChecking=yes/ask`,
  `ForwardAgent=no` and `ForwardX11=no`. Values must be plain (letters, digits
  and `. _ , : @ + / ~ ^ [ ] -`, not starting with `-`), and options can't be
  clustered (`-4C` is written `-4 -C`). Anything else is refused in the review.
  `-L` and `-D` may only listen on this computer (a bare port, `localhost`,
  `127.0.0.1` or `[::1]`), so an import can't open your SSH session to the
  network. You can still add other options by hand to a session you create
  yourself.
- **Weak algorithms are flagged.** Options that turn on outdated algorithms
  (CBC ciphers, MD5, SHA-1 key exchange, `ssh-rsa`, `ssh-dss`) are allowed,
  since old network gear can need them, but the review shows a warning.
- **No stored passwords.** “Use stored password” is switched off on every
  imported or replaced session.

## Password vault

Prefer SSH keys with `ssh-agent`; the vault is for devices where you must use a
password. Creating the vault asks for a master password twice. **There is no
recovery: if you forget the master password, the stored passwords are lost.**

- **SSH (per-session):** tick **Use stored password** in the session dialog; the
  password goes to the vault, never the session file. ssh calls
  `zterminal-askpass` (`SSH_ASKPASS_REQUIRE=force`) over a private one-shot Unix
  socket.
- **SSH (shared credential profiles):** manage reusable named credentials
  (e.g. `Enterprise`) via **Settings → Password Vault → Credential Profiles…**
  (or **Manage…** in the Sessions dialog). Profiles live only inside `vault.bin`;
  sessions store only the profile's UUID (`ssh/credentialProfile`). Rotating a
  profile's password updates every referencing session immediately. Profiles can
  also supply an optional default username (used when the session's username is
  empty) and optional host-pattern / folder scopes; out-of-scope or deleted
  profiles fall back to SSH's normal interactive prompt, and jump-host prompts
  never receive the profile password.
- **Serial:** set Login user / password, then Session → Send Stored Login.
- **Bound to the target.** Each stored password remembers what it was saved
  for (`user@host:port` as ssh will really use it, including `-l`, `-p`,
  `-o User/Port/HostName` in the extra options; or the serial device). If the
  session now points somewhere else (edited, or replaced by an import), the
  password is not sent: zterminal asks, and only **Use It for …** re-binds it.
  Passwords stored by 1.0.x are bound to their session's current target at
  the first unlock after upgrading.
  A credential profile is shared, so it keeps a list of approved targets
  instead: without a host scope, zterminal asks before it first sends the
  profile's password to a target it hasn't been approved for. A matching host
  scope counts as approval. Profiles from 1.10.0 and 1.11.0 start with the
  targets of the sessions that use them, at the first unlock after upgrading.
- **Clean-up.** Deleting a session forgets its stored password; if the vault is
  locked, the deletion is queued (`vault.bin.pending-deletions`, names only)
  and done at the next unlock, which also removes passwords whose session no
  longer exists.
- **One unlock per process:** tabs and windows opened from inside zterminal share
  the unlocked vault. By default it stays unlocked until you lock it
  (Ctrl+Shift+L) or quit zterminal; the status bar then shows an open padlock
  with **∞**. Preferences > "Lock vault when idle" sets an idle timeout instead
  (the status bar shows it, e.g. "15 min"). The 15 minutes
  that 1.4.0 and earlier saved as their default are dropped once on upgrade; a
  timeout you set afterwards is kept.

The vault protects passwords **at rest**. It does not protect against malware
running as your user, root, or keyloggers while the vault is unlocked.

**Which prompt gets the stored password.** `zterminal-askpass` answers only a
password prompt that comes from the session's own target, as resolved by
`ssh -G` (so `~/.ssh/config` `HostName`/`User`/`HostKeyAlias` count):

- `user@host's password:` and `(user@host) Password:` (keyboard-interactive,
  OpenSSH 8.4+) are labeled by ssh itself; the label must be the target.
  Through a jump host (`-J`, `ProxyJump`, `ProxyCommand`) the jump host's own
  prompt therefore never receives the target's password — you type that one.
- A bare `Password:` (keyboard-interactive from older OpenSSH, or a device
  that sends its own prompt text) carries no label. It is answered only when
  there is **no** jump host or proxy; with one, it is refused, because the
  jump host could be the one asking. If your target only produces bare
  prompts behind a jump host, type the password (or use keys).
- Anything else (passphrases, host-key questions) is never answered from the
  vault. When a password prompt is refused, a note on the terminal says so.

**Process hardening (release builds).** zterminal disables its own core dumps
(soft limit 0) and, on Linux, marks itself non-dumpable, so other processes
of your user can't attach a debugger or read its memory through `/proc`, and a
crash doesn't write secrets to disk. Shells and programs it starts get your
original core-dump limit back. Debug builds skip this.

**Limits of memory hygiene.** The vault key and decrypted passwords live in
locked, guarded libsodium memory, and zterminal zeroes its own temporary
copies (including the serial send queue). Copies outside its control are not
covered: the text of password fields while you type (Qt's widget buffers and
the `QString` they return), QSerialPort's internal write buffer, and the
password inside the `ssh` process once delivered.

## Session logs

Session → Start Logging (Ctrl+Shift+G), or enable automatic logging in the
session dialog. Files go to `~/zterminal-logs/<session>-<YYYYMMDD-HHMMSS>.log`
(folder and per-line timestamps configurable in Preferences). Logs are plain
text (escape sequences stripped); full-screen programs (vim, less, htop) are
omitted. Logging pauses at password prompts and while vault dialogs are open so
passwords stay out of the log. Only what the terminal displays is logged, never
what you type.

## Copy and paste

Selecting copies (PRIMARY, and CLIPBOARD unless turned off); right-click pastes
CLIPBOARD; Ctrl+Shift+C/V also work, and so do ⌘C/⌘V on macOS. A paste that
contains a line break (LF, CR or CRLF, a single trailing one included) asks
first (**Paste N lines?**, with the line and character counts). Every way of
pasting goes through the same check: Edit → Paste (Ctrl+Shift+V, ⌘V on macOS),
Edit → Paste Primary (Shift+Insert), the Ctrl+right-click menu, right-click and
middle-click. The dialog shows the exact text to be pasted in a scrollable,
read-only monospace view; tab shows as ␉, carriage return as
␍, ESC as ␛, other C0 controls and DEL as their Control Pictures symbol, C1
controls as `\xNN`, and invisible characters (zero-width, direction-changing,
fillers, variation selectors, and the tag characters U+E0000–E007F that can hide
a whole ASCII message) as `\uNNNN` or `\UNNNNNNNN`, while line breaks stay real
line breaks. These stand-ins are highlighted, so a real ESC reads differently
from `␛` or `\x1b` typed out in the text. The notes under the summary say what
each kind is and what happens to it: control characters are removed before
sending, invisible ones and tabs are sent as they are (and, without bracketed
paste, a shell may take a tab as a completion request). A line longer than 1,024
characters continues on the next row after a highlighted ↪, which is not a line
break; this keeps the dialog quick, since a text view is slow to lay out a long
row. A paste is limited to 65,536 characters (Unicode code points, so an
emoji counts as one): anything longer is refused on every path, a single line
too, and nothing is sent (not even bracketed-paste markers); a warning gives the
paste's size and the limit. Anything up to the limit is shown in full, never
cut. **Cancel** is the default
button and has the focus, Escape cancels, and Enter never pastes; **Paste**
(Alt+P on Linux) needs a click, or Space or Enter while it has the focus. Single-line
pastes go straight through. The setting **Confirm before pasting multiple
lines** (Preferences → Mouse and clipboard, on by default,
`clipboard/confirmMultilinePaste`) turns the dialog off. After you confirm, the
original text is pasted, exactly as without the dialog. Bracketed paste is
honored when the program enabled it.
Pasted text never carries control characters: ESC, the other C0 controls
(except tab and line breaks), DEL and C1 are removed before sending, so a
paste can't end a bracketed paste early, inject escape sequences or send
Ctrl-keys. Bracketed paste only tells the program the text was pasted; what it
does with it is up to the program.

### Letting programs set the clipboard (OSC 52)

Programs such as tmux, vim and neovim can copy to the clipboard of the computer
you sit at, even over ssh, with an escape sequence (OSC 52). zterminal ignores
it unless you allow it:

- for a saved session: **Let programs set the clipboard (OSC 52)** in the
  session dialog (`session/clipboardWrite` in its INI file);
- for the current tab only: Session → **Let Programs Set the Clipboard**.

Turn it on only for hosts you trust. Any program there, or just showing a file
that contains the sequence, can then replace what you are about to paste. To
limit that:

- Programs can never read or clear the clipboard.
- Only the visible tab of the active window can change it, and the status bar
  says so each time.
- Control characters other than tab and line breaks are removed, and text that
  isn't valid UTF-8 or is over 1 MiB is dropped whole.
- An import file can't turn it on, and an export doesn't include it.

In tmux, also `set -s set-clipboard on`, and check that
`tmux info | grep Ms:` shows the capability; if it is missing, add
`set -as terminal-features ',xterm-256color:clipboard'`. To try it:
`printf '\033]52;c;%s\a' "$(printf hello | base64)"`, then paste.

### Program titles

Titles set by programs (OSC 0/2) are cut at 4 KB, and control and
bidirectional formatting characters are removed before they reach the window
or tab title.

## Status and known gaps

Current release: see the
[latest GitHub Release](https://github.com/sbj-ee/zterminal/releases/latest).
Not every version is released on its own; [CHANGELOG.md](CHANGELOG.md) lists them
all. What zterminal deliberately does not do (yet), from the
design notes in [docs/PLAN.md](docs/PLAN.md):

- **No split panes.** One session per tab; tabs only.
- **No hand-off to a running instance.** A zterminal started separately
  (`zt name` from a shell) is its own process and unlocks the vault on its own;
  tabs and windows opened from inside the app share one unlock.
- **Not implemented:** OSC 52 clipboard read (never allowed), OSC 8 hyperlinks and click-to-open URLs, sixel/kitty graphics, Telnet / raw
  TCP, PuTTY session import.
- **Platforms:** Linux amd64 and macOS arm64 only; no Windows, no Intel Mac, no
  Linux arm64 package.

- **Session groups are launch lists only** (see [Session groups](#session-groups)):
  no per-member title, startup command or working directory, no nesting, no
  sidebar, no export/import of groups, no `zterminal://` URL and no hand-off to a
  running instance.

## Building

Requires CMake 3.21+, a C++20 compiler, Ninja, Qt 6.4+ (Widgets, SerialPort,
Network, Test), and libsodium (pkg-config). libvterm is bundled under
`third_party/libvterm/`.

**Linux (Debian/Ubuntu):**

```sh
sudo apt-get install -y qt6-base-dev qt6-serialport-dev libsodium-dev pkg-config \
  libgl1-mesa-dev cmake ninja-build g++
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/app/zterminal
```

**Linux (Arch Linux / Omarchy):**

```sh
sudo pacman -S --needed base-devel cmake ninja qt6-base qt6-serialport libsodium pkgconf
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/app/zterminal
```

The Arch package is built with `packaging/arch/build-pkg.sh [output-dir]`
(as a non-root user), which produces
`zterminal-<ver>-1-x86_64.pkg.tar.zst` from the current commit.

**macOS (Apple Silicon, Homebrew):**

```sh
brew install qt cmake ninja libsodium pkg-config
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 \
  -DCMAKE_PREFIX_PATH="$(brew --prefix qt)" \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=14.0
cmake --build build
open ./build/app/zterminal.app
```

### Development overrides

`-DZTERMINAL_DEV_OVERRIDES=ON` (default only for `CMAKE_BUILD_TYPE=Debug`)
compiles in environment overrides for development, such as
`ZTERMINAL_ASKPASS` (path of the askpass helper). Release builds and packages
ignore them, so a modified environment can't substitute the program
that receives stored passwords. The tests don't need the option.

### Tests

```sh
ctest --test-dir build --output-on-failure      # headless (QT_QPA_PLATFORM=offscreen)
./tests/scripts/colortest.sh                    # run inside zterminal: 16/256/truecolor
```

The suites in `tests/` are Qt Test executables registered with CTest (see
`tests/CMakeLists.txt`). Each one runs with `QT_QPA_PLATFORM=offscreen` and its
own `XDG_CONFIG_HOME` under the build tree, so tests never read or write your
real `~/.config/zterminal`, and receives the CMake version as
`ZTERMINAL_EXPECTED_VERSION`. The serial suites need `socat`; CI installs it
and fails if they skip. Use `ctest -R tst_vault` to run a subset.

CI (`.github/workflows/ci.yml`) builds and tests every push to `main` and every
pull request on **Ubuntu 24.04** (Release, warnings as errors, `.deb`
packaging checks) and **macOS 15** (`macos-15` runner, arm64, `.dmg` packaging and bundle
checks), builds, installs and checks the **Arch Linux** package
(`zterminal-<ver>-1-x86_64.pkg.tar.zst`) in an `archlinux:base-devel` container,
plus an ASan/UBSan test run, clang-tidy on `core/`, `app/` and
`askpass/`, and 60-second libFuzzer runs of the harnesses in `fuzz/`. A nightly
workflow fuzzes each harness for 20 minutes (`fuzz-nightly.yml`).
Pull requests must also raise the version (job **Version increase**, see
[Version bumps](#version-bumps)). Dependabot updates the pinned GitHub Actions weekly; every update
waits for review and is merged by hand.

### Packages

```sh
cd build && cpack -G DEB          # Linux  -> zterminal_<version>_amd64.deb
packaging/arch/build-pkg.sh       # Arch   -> build-arch/zterminal-<version>-1-x86_64.pkg.tar.zst
cd build && cpack -G DragNDrop    # macOS  -> zterminal-<version>-Darwin.dmg
```

Pushing a `vX.Y.Z` tag that matches `project(zterminal VERSION …)` runs
`.github/workflows/release.yml`, which builds and publishes all three packages plus
`SHA256SUMS` and its minisign signature. Signing needs a one-time key setup:
see [docs/RELEASING.md](docs/RELEASING.md).

### Apple Developer ID signing (maintainers)

Before pushing a release tag, add all six secrets below under the repository's
**Settings → Secrets and variables → Actions → Repository secrets**. They are
repository secrets, not secrets of the `release` environment.

| Secret | Format |
| --- | --- |
| `MACOS_CERT_P12_BASE64` | Base64 of a Developer ID Application certificate and its private key, exported as a `.p12` file |
| `MACOS_CERT_PASSWORD` | The password chosen when exporting that `.p12` file |
| `APPLE_TEAM_ID` | The 10-character Apple Developer Team ID |
| `ASC_KEY_ID` | The App Store Connect API key ID |
| `ASC_ISSUER_ID` | The App Store Connect issuer ID (a UUID) |
| `ASC_KEY_P8_BASE64` | Base64 of the downloaded `AuthKey_XXXX.p8` file |

To create them:

1. In the Apple Developer account, create a **Developer ID Application**
   certificate if you do not already have one, and install it in the login
   keychain.
2. In Keychain Access, open **login**, select **My Certificates**, expand the
   Developer ID Application certificate so its private key is included, and
   export it as a `.p12` file with a password. That password is
   `MACOS_CERT_PASSWORD`.
3. Encode the `.p12` file and copy the result:

   ```sh
   base64 -i cert.p12 | pbcopy
   ```

   Save it as `MACOS_CERT_P12_BASE64`.
4. The Team ID is shown under Membership details in the Apple Developer
   account. Save it as `APPLE_TEAM_ID`.
5. In App Store Connect, open **Users and Access > Integrations > App Store
   Connect API**, and create a key with the **Developer** role. Download the
   `AuthKey_XXXX.p8` file. Apple lets you download it only once. The key ID is
   `ASC_KEY_ID`, and the issuer ID on that page is `ASC_ISSUER_ID`.
6. Encode the `.p8` file and save it as `ASC_KEY_P8_BASE64`:

   ```sh
   base64 -i AuthKey_XXXX.p8 | pbcopy
   ```

The tagged release workflow fails before building if any of these secrets is
missing. Its error names the missing secrets, and nothing is published. There
is no fallback to an unsigned or ad-hoc release. If signing, notarization,
stapling, or a Gatekeeper check fails, the release also fails.

The workflow imports the certificate into a temporary keychain and signs
inside-out with the hardened runtime: libraries, Qt plugins, frameworks, the
`zterminal-askpass` helper, and finally the app. No entitlements are used;
shells, SSH, and tmux run as separate processes. The app and then the DMG are
notarized and stapled, and `stapler` and `spctl` must accept both before the
checksums are written. The temporary keychain and decoded key files are
deleted whether the job succeeds or fails.

Pull request and push CI, as well as local `cpack` builds, use ad-hoc signing
and need none of these secrets. The minisign signature on `SHA256SUMS` is
separate and unchanged: the publish job still signs it with the secrets in the
protected `release` environment (see [docs/RELEASING.md](docs/RELEASING.md)).

## Version bumps

**Every pull request bumps the version** (rule of 2026-10-17), following
[semantic versioning](https://semver.org/): a **patch** bump for fixes and
documentation, a **minor** bump for features. A PR that bumps the version also
adds an entry to [CHANGELOG.md](CHANGELOG.md). Tags and releases are made
separately, only after review ([docs/RELEASING.md](docs/RELEASING.md)).
Dependabot's pull requests are exempt: they update only the pinned GitHub
Actions and never bump the version.

**Docs-only pull requests do not need a version bump.** A docs-only PR changes
only Markdown files (`*.md`) outside `.github/`, or Markdown and images
(`.png`, `.jpg`, `.jpeg`, `.gif`, `.svg`, `.webp`) under `docs/`. Code or workflow
changes still require a version bump, including when the same PR also changes
documentation.

CI checks this on every pull request: the job **Version increase**
(`scripts/check-version-increase.sh`) fails unless the PR's
`project(zterminal VERSION …)` is greater than the base branch's. It is
skipped for Dependabot PRs and for pushes to `main`, and it passes for
docs-only PRs. It is not a required status check.

The version itself is defined **only** by `project(zterminal VERSION x.y.z)` in
`CMakeLists.txt`. A PR that bumps the version also updates the top `CHANGELOG.md` heading
(`## x.y.z — YYYY-MM-DD`, dated when the PR is opened and updated if it merges
on a later day), the version in this README's header and its title example
(`zterminal x.y.z — <session>`); CI's **Version consistency** job
(`scripts/check-version.sh`) fails if they disagree. `src/version.hpp.in` is generated into the build tree; the window title, About,
`--version`, Info.plist, and the `.deb` / `.dmg` names all follow from it, and
the test suites compare against it (`ZTERMINAL_EXPECTED_VERSION`). There is no
separate Debian changelog or packaging file to edit: `cmake/Packaging.cmake`
(CPack) reads the same version.

## Layout

- `core/` — PTY, libvterm wrapper and scrollback, selection, settings, vault,
  update logic (no widgets)
- `app/` — Qt Widgets UI (`MainWindow`, `TerminalView`, Preferences, …)
- `tests/` — Qt Test suites plus `colortest.sh`
- `third_party/libvterm/` — bundled libvterm 0.3.3 (MIT) with fifteen local
  patches: thirteen fixes and faint/SGR 2 (see `third_party/libvterm/README.zterminal.md`)
- `askpass/` — `zterminal-askpass` (`SSH_ASKPASS` helper)
- `assets/icons/` — Zorro-Z PNG set (and macOS `.icns` input)
- `packaging/` — `zt` launcher and `.desktop` file; `packaging/arch/` — Arch Linux `PKGBUILD` template and build script
- `cmake/` — packaging, macOS bundle / macdeployqt, compiler warnings
- `fuzz/` — libFuzzer harnesses and seed corpus
- `tools/` — macOS bundle check, sanitizer suppressions
- `docs/` — design notes (`PLAN.md`), `RELEASING.md`, `HARDENING.md`, `THEMES.md`

## Files

| What | Linux | macOS |
|---|---|---|
| Preferences (`zterminal.ini`) | `~/.config/zterminal/` | `~/.config/zterminal/` |
| Sessions, groups, vault (`vault.bin`, `vault.bin.lock`), `update-state.ini`, custom themes | `~/.config/zterminal/` | `~/Library/Preferences/zterminal/` |
| Session logs (default) | `~/zterminal-logs/` | `~/zterminal-logs/` |

If `XDG_CONFIG_HOME` is set, it replaces both `~/.config` and, on macOS,
`~/Library/Preferences` above. The split on macOS comes from Qt. The
preferences file goes through `QSettings` in INI format, which Qt keeps under
`~/.config` on macOS too. Everything else uses Qt's generic config location,
which on macOS is `~/Library/Preferences`. A
`~/Library/Preferences/ee.sbj.zterminal.plist` is macOS's own per-app defaults
file; zterminal doesn't use it. Details: [SPEC.md](SPEC.md#10-runtime-files-and-configuration).

## Security

In short (details in the sections above and in [SECURITY.md](SECURITY.md)):

- The vault encrypts stored passwords **at rest** (Argon2id +
  XChaCha20-Poly1305); there is no recovery if you forget the master password,
  and it does not defend against malware running as you.
- Stored passwords are bound to the session's real target and are only sent to
  that target's own password prompt via `zterminal-askpass`.
- **Imported session files are untrusted.** They are shown for review before
  anything is written, and their extra ssh options must come from a short
  allowlist; anything else (such as `ProxyCommand` or
  `StrictHostKeyChecking=no`) is refused.
- Pastes are stripped of control characters; program-set titles are sanitized.
- Updates install only if `SHA256SUMS` verifies against the built-in minisign
  key (see [Verifying a release](#verifying-a-release)).

To report a vulnerability privately, see [SECURITY.md](SECURITY.md).

## License

MIT, see [LICENSE](LICENSE). The bundled libvterm is MIT, © Paul Evans (see
`third_party/libvterm/LICENSE`).
