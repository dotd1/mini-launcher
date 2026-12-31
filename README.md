# mini-launcher

A small app launcher on **Alt+Space**. Type, pick with the arrow keys, Enter to open, Esc to close.

- Finds Start menu and desktop shortcuts, plus `.bat` and `.exe` files on the desktop. Not files; use Everything for those.
- With no match, Enter runs what you typed, such as `cmd` or a folder path.
- Finds apps even when typed on the Russian layout.
- With no taskbar running ([light-shell](https://github.com/dotd1/light-shell) solo mode), a **Tray icons** section shows other programs' tray icons. Click and right-click work as usual.
- `mini-launcher.exe quit` stops it. It doesn't start with Windows by itself.

Works on its own. To install it together with solo mode, use the
[solo mode installer](https://github.com/dotd1/gamer11/tree/main/apps/solo-mode).

Build with `build.bat` (Visual C++ build tools).
