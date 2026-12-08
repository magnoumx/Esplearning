# ROB RUN build 27148287 — candidate source

This archive contains the injector and DLL source for the experimental
`candidate-27148287` runtime. The source is not a stable compatibility
release; see `OFFSETS-27148287-candidates.md` for verification limits.

Build on Windows x64 with Visual Studio C++ tools and Windows SDK:

```bat
build.bat
```

Outputs are written to `dist\`. Bundled ImGui/FreeType dependencies are
included. `Injector\x64\Release\Driver.sys` is a required **binary-only**
dependency copied unchanged by the build script; its source is not included.
The distributed injector is not the original `Injector.exe` in that folder.

After building, run `dist\RR-Injector.exe --check` and
`dist\RR-Injector.exe --check-build <path-to-GameAssembly.dll>` without
injection. The `--check-build` result alone does not establish runtime safety.
The separately distributed runtime ZIP contains the prebuilt files.

This source ZIP excludes prior-build evidence/dumps, build intermediates,
older release packages, local logs, and backup headers. The supplied SDK
archive is not bundled; it was an analysis input, not a build dependency.
