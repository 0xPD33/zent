# zent

A single-file, distraction-free Wayland text editor written in C and GTK4.

![zent typing, gliding caret, font zoom, and save pill](assets/demo.gif)

<sub>Recorded at 60 fps in Wayland ([watch MP4](assets/demo.mp4)).</sub>

## Screenshots

| Dark (follows system theme) | Light (follows system theme) |
| --- | --- |
| ![zent dark theme](assets/screenshot-dark.png) | ![zent light theme](assets/screenshot-light.png) |

## Design

- **One C file:** All editor code lives in `zent.c`.
- **Zero chrome:** No titlebar, no menu bar, no toolbar, no status bar, and no right-click context menu.
- **Native Wayland input:** Supports keyboard typing, dead keys, compose sequences, Wayland IME and voice dictation (`text-input-v3`), clipboard copy and paste, middle-click primary selection, drag-and-drop, and multi-step undo and redo.
- **Quiet motion:** Smooth 60/120 Hz gliding caret, gentle breathing blink while idle, and brief bottom-right feedback pills for manual save, zoom, and errors. Honors `gtk-enable-animations`.
- **Safe saves:** Writes atomically (`mkstemp` + `fsync` + `rename`) after a 1-second pause and on window close. Rejects binary and invalid UTF-8 files without modifying them.

## Usage

```sh
zent                    # Open persistent scratchpad (~/.local/share/zent/scratch.txt)
zent notes.txt          # Open or create a UTF-8 file
echo "hello" | zent     # Open piped UTF-8 text without touching the scratchpad
echo "hello" | zent out.txt
```

Launching `zent` again while the scratchpad is open focuses the existing scratchpad window. Opening a file that is already open focuses its window.

## Shortcuts

Standard text editor shortcuts (`Ctrl+C`, `Ctrl+X`, `Ctrl+V`, `Ctrl+A`, `Ctrl+Z`, `Ctrl+Shift+Z`, `Ctrl+Y`, word navigation, and `Tab`) work normally.

| Shortcut | Action |
| --- | --- |
| `Ctrl+S` | Save immediately |
| `Ctrl+=` / `Ctrl+-` | Increase or decrease font size (`10px` to `48px`) |
| `Ctrl+0` | Reset font size to `18px` |
| `Ctrl+Q` / `Ctrl+W` | Save and close window |
| `Esc` | Clear active text selection |

If a save fails on close (for example, on a read-only file), `zent` keeps the window open and shows an error pill. Close a second time within 5 seconds to discard changes.

## Build

### Plain `gcc`

Requires `gcc`, `pkg-config`, and GTK4 development headers (`gtk4`).

```sh
gcc -std=c11 -O2 -Wall -Wextra zent.c $(pkg-config --cflags --libs gtk4) -lm -o zent
```

### Nix Flake

```sh
nix build
nix run
nix develop
```
