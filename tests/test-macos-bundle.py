#!/usr/bin/env python3
"""Test the macOS bundle checker and the release secret check with fake tools.
Runs on Linux and macOS without building or launching the app."""
import os
import plistlib
import shutil
import subprocess
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parent.parent
check = root / "tools" / "macos" / "check-bundle.sh"
sign = root / "tools" / "macos_sign_notarize.sh"


def run(script, *args, env):
    p = subprocess.run(["bash", str(script), *map(str, args)], text=True,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
    return p.returncode, p.stdout


def ok(result):
    assert result[0] == 0, result[1]
    return result[1]


def fails(result, text):
    assert result[0] == 1, result[1]
    assert text in result[1], result[1]


with tempfile.TemporaryDirectory(prefix="zterminal-bundle-test-") as t:
    tmp = Path(t)
    app = tmp / "zterminal.app"
    contents = app / "Contents"
    bindir = tmp / "bin"
    bindir.mkdir()
    for f in ["MacOS/zterminal", "MacOS/zterminal-askpass",
              "PlugIns/platforms/libqcocoa.dylib",
              "Frameworks/QtCore.framework/Versions/A/QtCore",
              "Frameworks/libsodium.26.dylib"]:
        p = contents / f
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text("MACHO")
        p.chmod(0o755)
    for f in ["Resources/zterminal.icns", "Resources/qt.conf"]:
        p = contents / f
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text("data")
    plist = contents / "Info.plist"
    with plist.open("wb") as f:
        plistlib.dump({"CFBundleIdentifier": "ee.sbj.zterminal",
                       "NSLocalNetworkUsageDescription": "Local network access"}, f)
    (contents / "Frameworks/QtCore.framework/Versions/Current").symlink_to("A")

    tools = {
        "file": r"""
if grep -q MACHO "$2"; then
  case "$2" in
    */MacOS/*) echo 'Mach-O 64-bit executable arm64' ;;
    *) echo 'Mach-O 64-bit dynamically linked shared library arm64' ;;
  esac
else
  echo 'ASCII text'
fi
""",
        "otool": r"""
mode="$1"; f="$2"
case "$mode" in
  -L)
    echo "$f:"
    if [ -n "$FAKE_BAD" ] && [ "$f" = "$FAKE_APP/Contents/MacOS/zterminal" ]; then
      printf '\t/opt/homebrew/lib/libbad.dylib (compatibility version 1.0.0)\n'
    fi
    printf '\t@rpath/QtCore.framework/Versions/A/QtCore (compatibility version 6.0.0)\n'
    ;;
  -l)
    echo '      cmd LC_RPATH'
    echo '         path @executable_path/../Frameworks (offset 12)'
    ;;
  *) exit 1 ;;
esac
""",
        "codesign": r"""
for f; do :; done
if [ "$1" = "-dv" ]; then
  if [ "$FAKE_SIGNING" = developer ]; then
    team=ABCDE12345
    if [ -n "$FAKE_MISMATCH" ] && [ "$f" = "$FAKE_APP/Contents/MacOS/zterminal-askpass" ]; then
      team=OTHER12345
    fi
    echo 'CodeDirectory v=20500 flags=0x10000(runtime) hashes=1'
    echo "TeamIdentifier=$team"
  else
    if [ "$FAKE_SIGNING" = adhoc-runtime ]; then
      echo 'CodeDirectory v=20500 flags=0x10002(adhoc,runtime) hashes=1'
    else
      echo 'CodeDirectory v=20400 flags=0x2(adhoc) hashes=1'
    fi
    echo 'Signature=adhoc'
    echo 'TeamIdentifier=not set'
  fi
elif [ "$1" = "--force" ]; then
  printf '%s\n' "$*" >> "$FAKE_LOG"
fi
""",
    }
    for name, body in tools.items():
        p = bindir / name
        p.write_text("#!/usr/bin/env bash\n" + body)
        p.chmod(0o755)

    secrets = ["MACOS_CERT_P12_BASE64", "MACOS_CERT_PASSWORD", "APPLE_TEAM_ID",
               "ASC_KEY_ID", "ASC_ISSUER_ID", "ASC_KEY_P8_BASE64"]
    base = dict(os.environ)
    for name in secrets:
        base.pop(name, None)
    base.update(PATH=str(bindir) + os.pathsep + os.environ["PATH"],
                FAKE_APP=str(app), FAKE_BAD="", FAKE_MISMATCH="",
                FAKE_SIGNING="adhoc", FAKE_LOG=str(tmp / "sign.log"))

    ok(run(check, app, env=base))
    fails(run(check, app, env=dict(base, FAKE_SIGNING="adhoc-runtime")), "BAD SIGNING")

    signature = contents / "_CodeSignature"
    signature.mkdir()
    (signature / "CodeResources").write_bytes(b"signature")
    ok(run(check, app, env=base))

    developer = dict(base, FAKE_SIGNING="developer")
    ticket = contents / "CodeResources"
    ticket.write_bytes(b"fake notarization ticket")
    ok(run(check, app, env=developer))
    fails(run(check, app, env=dict(developer, FAKE_BAD="1")), "LINK ")
    fails(run(check, app, env=dict(developer, FAKE_MISMATCH="1")), "TEAM/SIG MISMATCH")

    ticket.unlink()
    ticket.mkdir()
    fails(run(check, app, env=developer), "Contents/CodeResources must be a regular file")
    ticket.rmdir()

    for target in [plist, contents / "missing-ticket"]:
        ticket.symlink_to(target)
        fails(run(check, app, env=developer), "Contents/CodeResources must be a regular file")
        ticket.unlink()

    if hasattr(os, "mkfifo"):
        os.mkfifo(ticket)
        fails(run(check, app, env=developer), "Contents/CodeResources must be a regular file")
        ticket.unlink()

    ticket.write_bytes(b"fake notarization ticket")
    seal = signature / "CodeResources"
    seal.unlink()
    fails(run(check, app, env=developer),
          "Contents/_CodeSignature/CodeResources must be a regular file")
    seal.symlink_to(plist)
    fails(run(check, app, env=developer),
          "Contents/_CodeSignature/CodeResources must be a regular file")
    seal.unlink()
    signature.rmdir()

    signature.write_bytes(b"not a directory")
    fails(run(check, app, env=developer), "Contents/_CodeSignature must be a directory")
    signature.unlink()

    moved = tmp / "signature"
    moved.mkdir()
    (moved / "CodeResources").write_bytes(b"signature")
    signature.symlink_to(moved, target_is_directory=True)
    fails(run(check, app, env=developer), "Contents/_CodeSignature must be a directory")
    signature.unlink()
    shutil.move(str(moved), str(signature))
    ok(run(check, app, env=developer))

    # Release signing fails closed when any repository secret is missing.
    dmg = tmp / "zterminal.dmg"
    dmg.write_bytes(b"dmg")
    runtime = tmp / "runtime"
    runtime.mkdir()
    secret_env = dict(base, RUNNER_TEMP=str(runtime))
    for i, name in enumerate(secrets):
        secret_env[name] = "dummy-secret-value-%d" % i
    ok(run(sign, "detect", env=secret_env))
    for missing in [[name] for name in secrets] + [secrets]:
        env = dict(secret_env)
        for name in missing:
            env[name] = ""
        for args in [("detect",), ("setup-keychain",), ("notarize-dmg", dmg)]:
            result = run(sign, *args, env=env)
            fails(result, "::error::")
            out = result[1]
            for name in missing:
                assert name in out, out
            assert "dummy-secret-value-" not in out, out
            assert not (runtime / "zterminal-notarize").exists()
            assert dmg.read_bytes() == b"dmg"

    # Inside-out signing includes the askpass helper and adds no entitlements.
    ok(run(sign, "sign-app", app, "TESTIDENTITY", env=base))
    lines = (tmp / "sign.log").read_text().splitlines()
    for line in lines:
        assert "--options runtime --timestamp --sign TESTIDENTITY" in line, line
        assert "--deep" not in line and "--entitlements" not in line, line

    def index(path):
        suffix = " " + str(path)
        matches = [i for i, line in enumerate(lines) if line.endswith(suffix)]
        assert len(matches) == 1, (path, lines)
        return matches[0]

    order = [index(contents / "Frameworks/libsodium.26.dylib"),
             index(contents / "PlugIns/platforms/libqcocoa.dylib"),
             index(contents / "Frameworks/QtCore.framework"),
             index(contents / "MacOS/zterminal-askpass"),
             index(app)]
    assert order == sorted(order), lines

print("test-macos-bundle: OK")
