# Soccer Physics • Christmas Edition 1.04 test

Built locally from v1.02 (748ccf4cbb361236ef1c4d5ee82cf75145546d91). Install the standalone VPK with VitaShell. It replaces the existing SOCP00001 bubble. Back up the 1.02 learner before testing if you plan to downgrade. Gameplay works without Wi-Fi.

![Christmas menu](screenshots/menu.png)

## Controls

| Action | Button |
| --- | --- |
| Move through menus | D-pad |
| Confirm / rematch or play the next match | Vita system confirm button |
| Back / leave after a match | Vita system cancel button |
| Normal, Godlike, Nightmare | Square on main menu |
| Settings | Select on main menu |
| Red team | Up or touch left half |
| Red keeper alone | D-pad Left or left GK |
| Blue team in two-player mode | Triangle or touch right half |
| Blue keeper alone in two-player mode | Square or right GK |
| Pause / resume | Start |
| Quit match | Select |

The CPU takes blue in one-player mode. The game checks the Vita Enter assignment on launch. A gap over 300 ms on the wall or process clock pauses a match and discards the elapsed interval. Press Start to resume. Test sleep during a goal and during kickoff on a real Vita.

## Match rules

Each finite match ends at five goals. Select Settings to choose a single match or a series to five or ten match wins. Rematch advances the series until someone wins it. Returning to the menu ends the series. Endless overrides series scoring. Settings shows the current and longest streak of completed single-player Nightmare match wins. Other modes leave both counters alone. Settings and records live in ux0:data/SOCP00001-season.txt.

![Snow and series score](screenshots/match.png)

Snow starts enabled. The 80 pitch segments accumulate blown snow. From seconds 18 to 27 of each 32-second cycle, gusts speed up flakes and increase deposition. Snow reduces contact friction. Deep patches resist running, moving players compact tracks and grounded players can slip. A goal keeps the weather and pitch. A new match clears them. Endless keeps snow falling indefinitely. The Vita draws the flakes and snow banks in one batch.

Ball tuning reduces flight damping, raises kick restitution and enables continuous collisions. Deep snow softens rebounds. A trapped ball gets a small upward impulse after 3.4 simulation seconds inside a 0.4-unit radius. After two failed attempts, kickoff repeats with the score intact. These settings are provisional. Video playback was unavailable.

## Nightmare learner

The striker tests 4, 2 or 6 physics steps ahead. At 17 ms per simulation step those windows span 68, 34 and 102 ms. The keeper adds two steps. The controller integrates gravity and linear drag while projecting the torso at constant velocity. It checks for a ball in reach without predicting intervening collisions. Pursuit and stronger kicks remain. The corrective balance torque is disabled.

Both roles share three values initialized at 128. Each blue goal rewards the chosen window with 255 and each red goal assigns 0. The integer update is floor((7 × old + reward + 4) / 8). The highest value wins, with ties going to the first index. Every seventh goal the learner samples index (counter / 7) modulo 3. The byte counter wraps at 256.

The ten bytes of ux0:data/SOCP00001-ai.bin contain ASCII SPAI, version 2, goal counter, policy index and three values. A valid six-byte version 1 profile migrates on the next Nightmare goal. Unknown or truncated profiles stay untouched and learning continues in memory. Delete the file with the game closed to reset. Inspect a copy with `python3 tools/dump_ai.py tests/ai.bin`. The included sample is from the snowy desktop league and is never installed.

## Updates

A background worker checks [the latest GitHub release](https://api.github.com/repos/disp06/Soccer_Physics_ps_vita/releases/latest) on launch. Select → About / Updates → confirm retries manually. Publish a stable vX.YY tag with one lowercase .vpk asset and GitHub's sha256 digest. The game will offer only a newer version. Confirming authorizes download and installation. Interrupted downloads resume on the next confirmed attempt for that digest. Offline or TLS errors leave the game playable.

The worker uses HTTPS and the bundled Mozilla CA list. It checks the asset size and SHA-256 before renaming the partial file. At the menu the game rechecks the digest, restricts extraction paths and sizes, checks ZIP CRCs and the SOCP00001 title ID, and tries the system package installer with the existing bubble's package metadata. On success relaunch from LiveArea. No reboot is requested. The installer path is experimental. If metadata is inaccessible or promotion fails, install ux0:data/SOCP00001-update.vpk with VitaShell. No privileges were added to the main executable.

## Build and regression tests

Use VitaSDK with libvita2d, curl-mbedtls, mbedtls, zlib and zstd. Set VITASDK to its root. The test ZIP includes pinned dependencies in third. For a fresh checkout fetch them with `python3 tools/dependencies.py`.

```sh
make -f Makefile.vita -j4
make -f Makefile.desktop -j4
./sp_desktop soccerphydata tests/christmas.txt
mkdir -p tmp/snow tmp/dry
(cd tmp/snow && ../../sp_desktop ../../soccerphydata --league 10)
(cd tmp/dry && DRY=1 ../../sp_desktop ../../soccerphydata --league 10)
```

Start in empty test folders for cold runs. Reuse them to exercise saved policies. The harness asserts keeper isolation, overlapping button releases and pause after a simulated time gap. It runs the actual physics against a fixed baseline holding Up for 9 of every 37 frames. It prints goals and wins, with a five-minute simulated limit per match. A winning run alone does not establish that learning improves play. Run tests/infinity.txt through the same desktop runner for an extended snow check.

## Credits

Original game by Otto-Ville Ojala. Original artwork, music and sound effects belong to their respective rights holders. Vita port using Box2D, libvita2d and stb. Includes cJSON 1.7.18 and MiniZip from zlib 1.3.1 with notices in source. CA bundle from [curl](https://curl.se/docs/caextract.html).
