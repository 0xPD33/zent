# zent

A single-file, distraction-free Wayland text editor written in C and GTK4.

![zent typing, gliding caret, font zoom, and save pill](assets/demo.gif)

<sub>Recorded at 60 fps in Wayland ([watch MP4](assets/demo.mp4)).</sub>

## Screenshots

| Dark (follows system theme) | Light (follows system theme) |
| --- | --- |
| ![zent dark theme](assets/screenshot-dark.png) | ![zent light theme](assets/screenshot-light.png) |

## Why

Most editors open with tabs, toolbars, sidebars, and prompts when you only want a blank surface to type, paste, or dictate text. `zent` opens straight into the text buffer inside one borderless Wayland window.

All editor code lives in one C11 file ([`zent.c`](zent.c)). It delegates text shaping, clipboard handling, and Wayland `text-input-v3` input to GTK4 so normal writing tools work without custom protocol hacks.

## Features

- **Zero chrome:** No titlebar, no menu bar, no toolbar, no status bar, and no right-click context menu.
- **Native Wayland input:** Supports keyboard typing, dead keys, compose sequences, Wayland IME and voice dictation (`text-input-v3`), clipboard copy and paste, middle-click primary selection, drag-and-drop, and multi-step undo and redo.
- **Quiet motion:** Smooth 60/120 Hz gliding caret, gentle breathing blink while idle, and brief bottom-right feedback pills for manual save, zoom, and errors. Honors `gtk-enable-animations`.
- **Automatic dark and light themes:** Reads `gtk-interface-color-scheme` (with fallback to `gtk-application-prefer-dark-theme`) and switches palettes smoothly.
- **Safe saves:** Writes atomically (`mkstemp` + `fsync` + `rename`) after a 1-second pause and on window close, preserving permissions and resolving existing symlinks.
- **Single-instance routing:** Launching `zent` again while the scratchpad is open focuses the existing scratchpad window. Opening an already-open file focuses its window.
- **Binary guard:** Rejects non-UTF-8 files, NUL bytes, and directories with a clear `stderr` message and non-zero exit code.

## Usage

```sh
zent                    # Open persistent scratchpad
zent notes.txt          # Open or create a UTF-8 file
echo "hello" | zent     # Open piped UTF-8 text without touching the scratchpad
echo "hello" | zent out.txt
```

### Storage and Recovery

- The scratchpad saves to `$XDG_DATA_HOME/zent/scratch.txt` (default: `~/.local/share/zent/scratch.txt`).
- Piped stdin without a file path opens an untitled buffer and never overwrites `scratch.txt`.
- Launching from a keybind or app launcher (where `stdin` is `/dev/null`) opens the persistent scratchpad normally.
- If a save fails on close (for example, on a read-only file), `zent` keeps the window open and shows an error pill. Close a second time within 5 seconds to discard changes.

## Shortcuts

Standard text editor shortcuts (`Ctrl+C`, `Ctrl+X`, `Ctrl+V`, `Ctrl+A`, `Ctrl+Z`, `Ctrl+Shift+Z`, `Ctrl+Y`, word navigation, and `Tab`) work normally.

| Shortcut | Action |
| --- | --- |
| `Ctrl+S` | Save immediately |
| `Ctrl+=` / `Ctrl+-` | Increase or decrease font size (`10px` to `48px`) |
| `Ctrl+0` | Reset font size to `18px` |
| `Ctrl+Q` / `Ctrl+W` | Save and close window |
| `Esc` | Clear active text selection |

## Build and Install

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

To add `zent` to a NixOS or Home Manager flake, pass this repository as a flake input and add `inputs.zent.packages.${pkgs.system}.default` to your packages list.

### Compositor Keybind Example (Niri)

Because `zent` is borderless and single-instance in scratchpad mode, binding it to one hotkey works as an instant scratchpad:

```kdl
Mod+N { spawn "zent"; }
```

## License

MIT — see [LICENSE](LICENSE).
