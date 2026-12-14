# Soccer Physics for PS Vita

Native C++ port of Otto-Ville Ojala's Soccer Physics. The Vita build uses Box2D for physics, vita2d for graphics and a software mixer for music and sound effects.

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
