# Building

```sh
cmake --preset native && cmake --build --preset native && ctest --preset native
source /pis/tools/emsdk/env.sh      # for the web build
cmake --preset web && cmake --build --preset web && ctest --preset web
```

The presets are in `CMakePresets.json`. Each build keeps two folders apart:

| Folder | What | Can be |
|---|---|---|
| `build/` | the native programs: `matneo`, `matneo-check`, `matneo-usb`, `matneo-dis`, `matneo-cputest`; our applets in `build/applets/` (`editor`, `irterm`, `hello`, `bounce` `.os3kapp` and `applets.json`) | copied or packed as it is |
| `build-web/` | the web site only: `index.html`, `style.css`, the scripts, `matneo.js`, `matneo.wasm`, `applets/` | deployed to a static web server as it is |
| `.tmp/build/`, `.tmp/build-web/` | CMake's own files, objects, test programs, test applets (`sdk_check`, `editor_bench`...), test output (`page-test.png`...), `compile_commands.json` | deleted at any time |

- The output folder is the cache variable `MATNEO_OUTPUT_DIR` (default `build/` or
  `build-web/` in the source tree). Change it with `-DMATNEO_OUTPUT_DIR=...`.
- Configured the old way, `cmake -S . -B build`, the programs stay in `build/` together with
  CMake's files, and `cmake -S . -B build-web` puts the site in `build-web/site`, so the site
  never mixes with the build files.
- With `emcmake`: `emcmake cmake -S . -B .tmp/build-web` is the same as `--preset web`.
  The preset finds emsdk through `EMSDK` (set by `/pis/tools/emsdk/env.sh`) and emsdk's own
  Node for the web tests.
- Applets of your own (`matneo_add_applet` in [applet-sdk.md](applet-sdk.md)) are written to
  the binary folder, e.g. `.tmp/build/myapplet.os3kapp`.
- For clangd, link `compile_commands.json` from `.tmp/build/` into the source folder
  (`ln -s .tmp/build/compile_commands.json`; ignored by git).
