# Releasing zterminal

1. Make sure `project(zterminal VERSION x.y.z)` in `CMakeLists.txt` has the version to release (every PR already bumps it and adds its dated `CHANGELOG.md` entry; change nothing else). **Changelog dates:** each PR writes its heading as `## X.Y.Z — YYYY-MM-DD` with the date it is opened, and updates it if it merges on a later day. There are no "unreleased" headings, and the date is not changed again at release time (that edit would need its own version bump); the GitHub Release records the publication date. The release workflow refuses an undated top heading (`scripts/check-version.sh --tag`).
2. Make sure the six Apple Developer ID repository secrets are set (see
   [Apple Developer ID signing (maintainers)](../README.md#apple-developer-id-signing-maintainers)).
   The release fails before the macOS build if any is missing.
3. Merge to `main`, then tag and push: `git tag vX.Y.Z && git push origin vX.Y.Z`.
4. `.github/workflows/release.yml` builds and tests on Linux (Ubuntu and an
   Arch Linux container) and macOS, packages the `.deb`, the Arch
   `.pkg.tar.zst` and the `.dmg`, signs and notarizes the
   macOS app and DMG with an Apple Developer ID, writes `SHA256SUMS` (one line per
   package), **signs it** with minisign
   (`SHA256SUMS.minisig`), checks that signature against the public key in
   `core/UpdateSigningKey.cpp` at the tagged commit, and creates the GitHub
   Release. Without the signing secrets, or with no public key in the source,
   the publish job stops and nothing is released.

## Signing key (one-time setup)

The in-app updater installs only releases whose `SHA256SUMS` verifies against
the minisign public key compiled into the app, so a compromised GitHub release
alone can't push malware to users.

1. **Generate the key on your own machine** (not in CI, not on a shared box):

   ```sh
   brew install minisign            # or: sudo apt install minisign
   minisign -G -p zterminal-release.pub -s zterminal-release.key
   ```

   Choose a strong password. `zterminal-release.key` is the secret key
   (encrypted with that password); `zterminal-release.pub` is public.

2. **Keep the secret key safe:** store `zterminal-release.key` and its password
   in your password manager, plus an offline backup (an encrypted USB stick).
   If it is lost, users on the old key can't update in-app any more (they'd
   install the next release by hand); if it leaks, rotate it (below).

3. **Give CI the key** as secrets of the protected `release` environment
   (never committed). The environment requires a reviewer's approval before
   the publish job runs, and only `v*` tags may deploy to it:

   ```sh
   gh secret set MINISIGN_SECRET_KEY -R sbj-ee/zterminal --env release < zterminal-release.key
   gh secret set MINISIGN_PASSWORD   -R sbj-ee/zterminal --env release   # paste the password when asked
   ```

   Then remove any repository-wide copies so no other job can read them:
   `gh secret delete MINISIGN_SECRET_KEY -R sbj-ee/zterminal` and the same for
   `MINISIGN_PASSWORD`. On each release, approve the waiting **Publish** job
   (Actions → the run → Review deployments).

4. **Embed the public key:** copy the second line of `zterminal-release.pub`
   (it starts with `RW`) into `kUpdateSigningPublicKey` in
   `core/UpdateSigningKey.cpp`, and replace `<release public key>` in the
   README's Install section with it. Commit, then release as usual.

5. Check a release by hand once:

   ```sh
   minisign -Vm SHA256SUMS -P RWQfb7N3uguWMhJ7jsE/Z0hZ7pDWHQ9OEeWSBTlN/R5bxQ8HWSMxp/l9
   ```

## Transition from 1.0.x

1.0.x verifies only SHA-256 (from the same release). The first release with
signing is installed through 1.0.x's updater as before, or by hand; from then on
every update is signature-checked. Ask users to verify that first release with
`minisign -Vm` if they install it manually.

## Rotating the key

Generate a new key pair, update the secrets and `core/UpdateSigningKey.cpp`,
and release. Clients that still have the old key can't verify releases signed
with the new key, so tell users to install that release by hand.

## Current release key

Key ID `32960BBA77B36F1F`:

```
RWQfb7N3uguWMhJ7jsE/Z0hZ7pDWHQ9OEeWSBTlN/R5bxQ8HWSMxp/l9
```
