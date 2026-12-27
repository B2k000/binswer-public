# binswer

[Deutsch](README.de.md)

**Experimental.** binswer is a lightweight GTK and WebKitGTK browser for CachyOS.

## Windows

See [Windows setup](windows/README.md) for the experimental Windows 11 x64 build with WebView2. The CachyOS version uses GTK and WebKitGTK.

## Install on CachyOS

Install the build dependencies if they are missing.

```sh
sudo pacman -S --needed base-devel gtk4 webkitgtk-6.0 glib2
sh ./install.sh
```

GTK 4.22 or later is required. Run the script as your regular user. It installs the executable in `~/.local/bin` and registers **binswer** and its duck icon in the application menu. `BINSWER_BIN_DIR` can select another absolute executable directory. The menu and icon use the XDG data directory.

You can also build and run directly from the project directory.

```sh
sh ./install.sh --build-only
./build/binswer
```

## Features

- A dark start page with the B2k logo and a DuckDuckGo search field. The address bar also accepts searches.
- Reorderable tabs. Use Ctrl+T to open a tab, Ctrl+W to close it, Ctrl+Tab to switch, Ctrl+Shift+T to reopen it, and Ctrl+L to focus the address bar.
- Inactive tabs unload after about three minutes and reload when selected. Tabs playing audio or capturing camera or microphone input stay loaded.
- A switchable ad and tracker blocker. Reload the open page to apply a change.
- English by default. Choose **Deutsch** in the toolbar to switch immediately. The choice is saved locally.
- WebKitGTK sandbox, certificate validation, and confirmation before camera or microphone access. Browsing data is ephemeral. binswer sends no telemetry.

## Measurements

| Loaded tabs | Startup | RAM (PSS) | Idle CPU |
| ---: | ---: | ---: | ---: |
| 1 | 396.2 ms | 290.1 MiB | 0.029 % |
| 5 | 647.5 ms | 565.7 MiB | 0.033 % |

Measured on CachyOS with GTK 4.24.2 and WebKitGTK 2.54.6 in an isolated KWin session using OpenGL. The benchmark loaded local HTML pages. Startup runs from process launch until all tabs have finished loading. Startup and proportional memory (PSS) are medians of three runs. Idle CPU is measured over 60 seconds, starting after a five-second pause, as a percentage of one logical CPU. The isolated benchmark ran without the desktop accessibility bridge.

## Known limitations

- The blocker uses a small built-in list of third-party domains. First-party ads and empty ad containers can still be visible.
- Tabs reload after unloading. Unsaved form data and other in-page state can disappear.
- Login cookies and tabs are session-only. The interface language persists across restarts.
- Camera and microphone prompts were tested with mock devices. Actual devices and media codecs depend on the local system.

## License

[MIT](LICENSE), copyright 2026 binbesser2000.
