# Product

<!-- impeccable:product-schema 1 -->

## Platform

web

## Users

- **Primary**: Windows users migrating from classic download managers (such as IDM) on hardware ranging from legacy Intel Pentium 4 PCs to modern Windows 11 machines who want fast, lightweight multi-segment downloads, HLS/video stream capture, and browser link interception with zero external runtimes.
- **Secondary (Power Users)**: Users relying on batch wildcards (`[01-99]`, `[a-z]`), CLI invocation (`--url`, `--minimized`), scheduled queues, `.ef2`/`.txt` import/export, and checksum verification (MD5, SHA-1, SHA-256).
- **Secondary (Vietnamese-Speaking General Users)**: Everyday users who prefer an approachable interface available in both Vietnamese and English.

## Product Purpose

OpenDM is a clean-room, ultra-lightweight native Windows download manager with familiar classic desktop workflows, multi-connection dynamic segmentation, HLS AES-128 downloading, Site Grabber, scheduler/queues, and browser integration — delivering reliable download speed and a tiny memory footprint (~13 MB RAM) without commercial licensing or third-party runtime dependencies.

## Positioning

A 100% clean-room native C++17 + Win32 implementation statically linked exclusively to standard Windows system DLLs (`WinHTTP`, `CNG BCrypt`, `Common Controls`, `UxTheme`), shipping both 64-bit (`x64`) and true 32-bit Intel Pentium 4 (`x86`, `-march=pentium4 -msse2 -mno-sse3`, zero SSE3+/AVX instructions) executables under ~2 MB.

## Operating Context

- **Desktop App**: Native Windows 7 SP1–Windows 11 application (`OpenDM.exe`) with system tray background mode, clipboard URL monitoring, floating Drop Target, and portable mode (`portable.flag`).
- **Browser Integration**: Unpacked Manifest V3 extension (`extension/`) communicating with `OpenDMHost.exe` over Windows Native Messaging and Named Pipe (`\\.\pipe\OpenDM_IPC_v1`).

## Capabilities and Constraints

### Implemented Capabilities
- Dynamic multi-segment HTTP/HTTPS downloads (1–32 connections, work-stealing, automatic non-Range single-stream fallback, `Content-Disposition` filename detection, expired-link recovery).
- Durable pause/resume and crash recovery via atomic `state.json` persistence.
- HLS (`.m3u8`) master/media playlist parser and Windows CNG AES-128-CBC decryption + assembly.
- Batch wildcard expansion (`[01-99]`, `[a-z]`), `.ef2`/`.txt` import & export, Site Grabber (depth 1–3, same-domain & file-type filters).
- Multi-queue Scheduler (start/stop schedule windows, max concurrent downloads, queue item ordering, completion actions), global & per-download Speed Limiter, and built-in MD5/SHA-1/SHA-256 verifier.
- **Bilingual UI (i18n)**: Live switching between English and Vietnamese (`View -> Language` or `Options -> General`) across menus, toolbar, tree categories, list columns/statuses, status bar, empty state, and all dialogs.
- **Native Windows Dark Mode (`Light / Dark / System`)**: Accessible (`>= 4.5:1`) dark theme across the main workbench, custom-drawn headers/status bar/tabbed dialogs, system theme auto-sync (`WM_SETTINGCHANGE`), and extension popup (`prefers-color-scheme: dark`).
- **Progressive Liquid Glass Chrome**: Opt-in translucent frosted glass styling (`dwmapi` DWM Acrylic/Mica + rounded corners + luminous rim loaded dynamically on Windows 10/11, frosted toolbar backdrop, `4×4` supersampled Drop Target capsule, and `backdrop-filter` in extension), degrading to zero-overhead flat opaque surfaces on Pentium 4 / Windows 7.

### Technical & Legal Constraints
- True 32-bit Intel Pentium 4 (`x86` SSE2, no SSE3+/AVX) and `x64` compatibility.
- Zero non-Windows runtime DLL dependencies (no VC++ Redistributable, no MinGW runtime DLLs; `dwmapi.dll` loaded strictly dynamically via `LoadLibraryW`).
- Strictly clean-room implementation: no reverse engineering, no third-party proprietary code, icons, or trademarks.

### Future / Optional Roadmap
- Hardware-agnostic plugin/mirrors list enhancements or per-site credential profiles if requested later.

## Brand Commitments

- **Name**: **OpenDM** (`OpenDM.exe`, `OpenDMHost.exe`) — kept distinct from commercial download manager trademarks.
- **Distribution & Rights**: No open-source license (`All Rights Reserved` per `NOTICE.md`). Only official releases published by the author and private personal, non-commercial source viewing/builds are permitted; commercial use and redistribution are prohibited without written permission.
- **Familiarity Commitment**: Maintain a classic IDM-familiar desktop layout and interaction model so users migrating from IDM can orient immediately.

## Evidence on Hand

- Source tree and dual-architecture build scripts: `E:\open-idm\build.ps1`, `E:\open-idm\Makefile`.
- Compiled `x64` and `x86` binaries (`build\x64\OpenDM.exe`, `build\x86\OpenDM.exe`, under 2 MB each; ~12.8 MB working set in `--smoke-test`).
- Automated 8-group end-to-end test suite (`tests\run_tests.py`) passing on both `x64` and `x86`.
- Manifest V3 browser extension (`extension\`) and Native Messaging installer (`scripts\install-browser-integration.ps1`).
- Legal notice and documentation (`NOTICE.md`, `README.md`).
- **Absences (do not fabricate)**: No user testimonials, no external speed/throughput comparisons, and no public release hosting URLs exist.

## Product Principles

1. **Earned familiarity over novelty**: Respect classic Windows desktop download-manager mental models so migrating users never hesitate.
2. **Performance as a hard floor**: Every feature must run smoothly on Intel Pentium 4 hardware with minimal RAM and zero external runtime bloat.
3. **Clean-room integrity**: Original code, original assets, standard protocols, and explicit non-commercial legal boundaries.
4. **Predictable state and recovery**: Downloads survive pauses, network drops, expired URLs, and restarts without data loss.
5. **Progressive accessibility and localization**: Keyboard-complete controls, crisp High-DPI scaling, Vietnamese/English i18n, and Windows Dark Mode support.

## Accessibility & Inclusion

- Full keyboard operability across main window and dialogs (`Ctrl+N`, `Del`, `Enter` submit, `Esc` dismiss, logical Tab order, visible focus outlines).
- PerMonitorV2 High-DPI scaling (100%–200%+) without clipped labels or unintended horizontal scrollbars.
- Bilingual Vietnamese / English UI (i18n) and native Windows Dark Mode support (`Light`, `Dark`, and `System (Auto)`).
