# Soccer Physics for PS Vita

Native C++ port of Otto-Ville Ojala's Soccer Physics. The Vita build uses Box2D for physics, vita2d for graphics and a software mixer for music and sound effects.

## 1.02 test build

Press Square twice from Normal to select Nightmare, then choose 1 Player. The third press returns to Normal. Up controls the red team.

Nightmare predicts the ball's path, steers the striker into position and brings the keeper back toward goal. It has stronger kicks and assisted balance. After each goal, it rewards or penalizes the current prediction window and occasionally tries a different one. This small offline learner can adapt across matches. Results depend on the opponent.

To reset learning, close the game and delete only `ux0:data/SOCP00001-ai.bin`. The desktop harness uses `SOCP00001-ai.bin` in the working directory. Run `./sp_desktop soccerphydata tests/nightmare.txt 1` twice to exercise saving and reloading.

## Install stable version 1.01

[Download SoccerPhysics-1.01.vpk](https://github.com/disp06/Soccer_Physics_ps_vita/releases/download/v1.01/SoccerPhysics-1.01.vpk) and install with VitaShell. The game runs offline and includes all runtime data. Install directly over version 1.00 (SOCP00001). The old external data folder is ignored.

[Release history](CHANGELOG.md)

![Main menu](screenshots/menu.png)
![Match](screenshots/match.png)

The screenshots come from the desktop test harness. The PS Vita build has been cross-compiled and package-checked. Physical console testing is pending.

## Controls

| Action | Control |
| --- | --- |
| Select and confirm | D-pad and Cross, or tap |
| Change CPU difficulty | Square in the menu |
| Left team | D-pad Up or tap the left side |
| Right team in two-player mode | Triangle or tap the right side |
| Pause | Start |
| Return to menu | Select |
| Rematch or leave after a match | Cross or Circle |

Play against the CPU or share the Vita with a second player. Choose first to five or endless play.

## Build

Use VitaSDK with libvita2d. Run `python3 tools/dependencies.py` and `make -f Makefile.vita -j4` from the project root. The packager reads the game files from `soccerphydata/` at build time. The installed game reads them from `app0:soccerphydata/`.

The desktop harness can run scripted checks with `make -f Makefile.desktop -j4` followed by `./sp_desktop soccerphydata tests/smoke.txt`.

## Credits

Original game by Otto-Ville Ojala. The Vita port uses Box2D, libvita2d and stb. Original artwork, music and sound effects belong to their respective rights holders. The Windows executable, Unity project data and Windows redistributables are excluded from this repository.
