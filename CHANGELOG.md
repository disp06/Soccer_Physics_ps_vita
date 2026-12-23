## 1.04 Christmas test

- Scaled both jump controls to 55% and added independent GK touch buttons.
- Scaled the series banner to 70% and anchored it two pixels from the top.

## 1.03 Christmas test

- Added persistent pitch snow, blizzards, drifts, slipping and softer snow rebounds.
- Added keeper-only controls, series, first-launch hint, Nightmare streaks and wake pause.
- Reduced Nightmare lookahead, removed assisted balance and versioned the learner file.
- Split the game core and added a seeded desktop league.
- Added a resumable GitHub updater with release SHA-256 checks and experimental package installation.

# Soccer Physics for PS Vita

## 1.02 — Test build

- Reduced in-flight drag by 45% and increased beach ball restitution from 0.60 to 0.80.
- Applied player grip and rebound per contact before the physics solver runs. A player touch no longer cancels the next ground bounce.
- Added Nightmare after Godlike with predictive interception, stronger kick motors, assisted balance and goalkeeper recovery.
- Save the results of three timing strategies locally after goals in Nightmare single-player games. Added a desktop replay for testing.

## 1.01 — Single-file installation

- Bundled all 32 runtime files, including the scene, collision layers, sprites, font, music and sound effects, in the VPK.
- Load assets directly from `app0:soccerphydata/`. Old external copies cannot override the bundled data.
- Keep the title ID `SOCP00001` for in-place upgrades. Diagnostic output can be written to `ux0:data/SOCP00001.log`.
- Updated the build for VitaSDK's libvita2d package and pinned Box2D and stb sources. Added a scripted desktop smoke test.

Install **SoccerPhysics-1.01.vpk** using VitaShell. No separate game data download, folder copy or network connection is required to play.

## 1.00 — Supplied Vita build

Native C++ port with one-player and local two-player matches, CPU difficulty selection, touch controls, first-to-five and endless modes, and randomized round modifiers. The original installation instructions used a separate data folder.
