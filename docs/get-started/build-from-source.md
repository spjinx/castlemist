# Build from source

Only do this if you want to change Castlemist. Everyone else can
[download the release](install.md).

## 1. Install the tools

| Tool | Get it |
| --- | --- |
| MSYS2 (GCC 13+, CMake 3.21+, Ninja) | <https://www.msys2.org/> |
| Git | <https://git-scm.com/download/win> |
| Rust (`rustup`, with the GNU target) | <https://rustup.rs> |

In **MSYS2 UCRT64**, run:

```bash
pacman -Syu
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja
```

Then add the target for Rust:

```powershell
rustup target add x86_64-pc-windows-gnu
```

!!! warning "Add MSYS2 to PATH"
    Add `C:\msys64\ucrt64\bin` to your Windows `PATH`, then open a new
    terminal. Without it, the build says `FAILED` with no error message.

## 2. Get the code

```powershell
git clone https://github.com/spjinx/castlemist.git
cd castlemist
powershell -ExecutionPolicy Bypass -File tools\setup\fetch_externals.ps1 -WithBgfx
```

The script downloads the libraries Castlemist needs. `-WithBgfx` adds the
optional **Game 1:1** view.

## 3. Build

```powershell
cmake --preset release
cmake --build --preset release
```

You get `build\release\bin\castlemist.exe`. Keep it inside the repository
folder. It finds `dumps\` by looking up from where it is.

## More

These pages are on GitHub, for developers:

- [building.md](https://github.com/spjinx/castlemist/blob/master/docs/building.md): presets and build problems.
- [testing.md](https://github.com/spjinx/castlemist/blob/master/docs/testing.md): the test gates.
- [architecture.md](https://github.com/spjinx/castlemist/blob/master/docs/architecture.md): how the code fits together.

**Next:** [First run](first-run.md)
