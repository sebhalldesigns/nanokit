# To build and check on Windows

The Windows side of the game features (branch `game-host`) was written on a Mac: `host/nk_window_win.c` and the DX12 choices in `src/render/gpu.c` have never been compiled or run on Windows. Go through this on the PC, fix what fails, then delete this file. Run windows only through `tools/run-hidden.ps1` unless the user is there to look (steps 5 and 6).

## 1. Build without the options: existing apps must not change
```
git fetch; git switch game-host
cmake --preset win-clangcl
cmake --build --preset win-clangcl
cmake --build --preset win-clangcl --target css_check html_check style_check js_check input_check
```
Run the five checks in `build/win-clangcl/bin`. Then compare with `main` (build it in a second worktree): `nk_demo.exe --shot` of `gallery.html`, `viewport.html`, `list.html`, `inputs.html` must be the same picture, and the exe about the same size.

## 2. Build with controllers and sound
```
cmake --preset win-clangcl -B build/win-game -DNANOKIT_GAMEPAD=ON -DNANOKIT_AUDIO=ON
cmake --build build/win-game
```
CMake's SDL summary should list `dinput`, `xinput`, `rawinput` and `wgi` (joystick) and `wasapi` (audio). Unresolved symbols from `hidapi` or `haptic` here would mean SDL's Windows joystick code needs an option that `thirdparty/CMakeLists.txt` turns off.

## 3. Without a window
```
$env:SCENE_TRACE = 1
build\win-game\bin\nk_scene.exe --shot scene.bmp --size 900x600 --scale 1.5 --touch --finger down,1,600,300 --finger move,1,640,300
```
Expect a 1350x900 picture of boxes with the panel over them; the log names the discrete GPU, `"bc":1`, `"timestamps":1` and 48 textures.

## 4. Real window on the hidden desktop
```
powershell -NoProfile -File tools/run-hidden.ps1 -Timeout 90 build\win-game\bin\nk_scene.exe --selftest self.bmp
powershell -NoProfile -File tools/run-hidden.ps1 -Timeout 90 build\win-clangcl\bin\nk_demo.exe --selftest demo.bmp
```
Expect: size mismatches 0; `full screen on` equal to the display's size; `off` equal to `before` (SDL alone would add a window frame here); `present vsync` near the display's rate; `latest` and `now` above it; `max_fps 50` near 50. Frame rates may be off on a hidden desktop: repeat them in step 5. Repeat with `$env:NK_GPU_PRESENT = "visual"` and compare.

## 5. With the user watching: nk_scene.exe
1. Full screen by F11, Alt+Enter and the button, from a normal and from a maximised window, and back: same size and place, round corners again, no resize edges or dragging while full screen. Alt+Tab away and back.
2. The button Vsync / Latest / Now: the frame rate in the panel; on the variable refresh display, the monitor's own rate counter should follow in "Now", without tearing.
3. Drag the window between monitors with different scaling: the panel keeps its physical size, the window's size follows, clicks land where they should. Change the scaling in Windows settings while it runs. Maximise, snap layouts on hover (the scene has no maximise button: check that one in nk_demo).
4. Mouse: drag, right drag, wheel; M captures (raw movement, no pointer), Escape releases; clicking while captured must not drag the window. WASD moves; not while typing in the field. Alt alone must not freeze the window.
5. Controllers: an Xbox one and a PlayStation or other one: sticks, triggers, A pauses and rumbles, unplug and plug in again.
6. Touch screen, if there is one: two fingers on the scene while a third scrolls the list.
7. Pause and lamp click sound. While paused and while minimised the process should use next to no CPU.

## 6. Existing apps
Build isopad and seb cloud against this branch without changing them: titlebar, snap layouts, live resizing, scaling and frame rate as before.
