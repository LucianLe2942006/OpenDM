---
description: Require bumping the OpenDM application, installer, and extension version on every bug fix or codebase update.
---

# OpenDM Project Rules

## Versioning Policy (Mandatory on Every Codebase Update or Bug Fix)

Whenever you fix a bug or make any update to the OpenDM codebase (`src/` or `extension/`), you **must** bump the version number before building and running final verification:

1. **Choose the increment:**
   - Increment `PATCH` (`X.Y.(Z+1)`) for bug fixes, UI refinements, or incremental updates.
   - Increment `MINOR` (`X.(Y+1).0`) for major new features or revamps (resetting `PATCH` to `0`).
   - Increment `MAJOR` only when explicitly requested by the user.

2. **Update all three synchronized version locations together:**
   - `src/common/version.h`:
     - `OPENDM_VERSION_MAJOR`, `OPENDM_VERSION_MINOR`, `OPENDM_VERSION_PATCH`, `OPENDM_VERSION_BUILD`
     - `OPENDM_VERSION_STR` (`"X.Y.Z"`), `OPENDM_VERSION_STR_W` (`L"X.Y.Z"`), and `OPENDM_VERSION_QUAD` (`"X.Y.Z.0"`)
     - *(Note: `src/ui/app.rc`, `src/installer/installer.rc`, `src/main.cpp`, `src/ui/main_window.cpp`, `src/installer/installer.cpp`, `src/common/types.h`, and `src/engine/http_client.cpp` all consume `version.h` automatically.)*
   - `src/ui/app.manifest`: Update `<assemblyIdentity version="X.Y.Z.0" .../>`.
   - `extension/manifest.json`: Update `"version": "X.Y.Z"`.

3. **Do NOT alter internal schema versions:**
   - Leave `root.set("version", 1);` in `src/common/storage.cpp` untouched (it tracks persisted `state.json` schema format, not the release version).

4. **Verify after building (`build.ps1 -Arch all`):**
   - Confirm PE `FileVersion` and `ProductVersion` on `build\x64\OpenDM.exe`, `build\x86\OpenDM.exe`, `build\x64\OpenDM-Setup-x64.exe`, and `build\x86\OpenDM-Setup-x86.exe` match `X.Y.Z.0`, and `extension/manifest.json` reports `"version": "X.Y.Z"`.
