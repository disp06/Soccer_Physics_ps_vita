# Soccer Physics for PS Vita

## 1.01 — Single-file installation

- Bundled all 32 runtime files, including the scene, collision layers, sprites, font, music and sound effects, in the VPK.
- Load assets directly from `app0:soccerphydata/`. Old external copies cannot override the bundled data.
- Keep the title ID `SOCP00001` for in-place upgrades. Diagnostic output can be written to `ux0:data/SOCP00001.log`.
- Updated the build for VitaSDK's libvita2d package and pinned Box2D and stb sources. Added a scripted desktop smoke test.

Install **SoccerPhysics-1.01.vpk** using VitaShell. No separate game data download, folder copy or network connection is required to play.

## 1.00 — Supplied Vita build

Native C++ port with one-player and local two-player matches, CPU difficulty selection, touch controls, first-to-five and endless modes, and randomized round modifiers. The original installation instructions used a separate data folder.
