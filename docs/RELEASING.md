# Making a release

A release is the development build, compiled for older systems. v0.5.8 was not:
its cutscenes ran at about 8 pictures a second for players and were fine in development, because the
fix sat on a branch and nobody ran the published file with default settings.

1. Commit everything to `main`.
2. Build with `SCR_VERSION=vX.Y.Z` set:
   - Linux: `tools/build_linux_v3.sh` (stops if ThinLTO or Wayland support is missing)
   - Windows: `cmake --preset windows-mingw && cmake --build --preset windows-mingw --target SonicColorsRecomp music_asset`,
     then `tools/package_windows_cross.sh -v vX.Y.Z` and `tools/package_windows_installer.sh -v vX.Y.Z`
3. Run `tools/release_smoke.sh <file>` on the AppImage and on the Windows zip. **Do not publish
   a file that fails.**
4. By hand, with the packaged file and no `config.ini`: watch a cutscene with sound, play a stage,
   press HOME. Do the Windows one on a real Windows PC; Wine does not stand in for its drivers,
   audio or controllers.
   Online play is experimental: `tools/release_smoke.sh` only checks that it is included and off.
   Try a host and a joiner by hand, and call it experimental and likely to crash in the release notes.
5. Publish exactly the files that were tested.

## Differences that remain on purpose

| | Development | Release |
|---|---|---|
| Linux instruction set | x86-64 | x86-64-v3 (AVX2), without fused multiply-add, so the game's arithmetic is the same |
| Linux C library | the host's | Ubuntu 24.04's, for older systems and the Steam Deck |
| Settings | your `config.ini` | defaults (FPS limit = display refresh) |
