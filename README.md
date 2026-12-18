# numkit/ide

[![C++20](https://img.shields.io/badge/C%2B%2B-20-blue.svg)](https://en.wikipedia.org/wiki/C%2B%2B20)

Native desktop and WebAssembly IDE and standalone companion apps (filesystem browser, workspace inspector, figure viewer, and terminal) for **[NumKit](https://github.com/numkit/numkit)**, built on **[GuiKit](https://github.com/guikit/guikit)** and **[keelcpp/keel](https://github.com/keelcpp/keel)** over the binary NKIP IPC protocol.

---

## SAST Tools

[![PVS-Studio](https://img.shields.io/badge/PVS--Studio-SAST%20Verified-01a8e5?style=for-the-badge)](https://pvs-studio.com/pvs-studio/?utm_source=website&utm_medium=github&utm_campaign=open_source)

[PVS-Studio](https://pvs-studio.com/pvs-studio/?utm_source=website&utm_medium=github&utm_campaign=open_source) - static code analyzer for Enterprise (C, C++, C#, Go, and Java) and Web (JS and TS) development.

---

## Executables

- **`numkit_ide`**: Full desktop/WebAssembly workstation (editor, interactive command console, workspace browser, variable inspector, docked/floating figures).
- **`numkit_filesystem`**: Standalone filesystem browser and directory explorer.
- **`numkit_workspace`**: Standalone tabular matrix, struct, and cell workspace inspector.
- **`numkit_figures`**: Standalone interactive 2D/3D figures viewer host.
- **`numkit_terminal`**: Standalone interactive REPL terminal host.

---

## Building

```bash
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```
