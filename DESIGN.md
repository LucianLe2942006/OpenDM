---
name: OpenDM
description: Classic Windows multi-segment download-manager workbench in Cobalt Blue & Silver/Charcoal chrome with Pentium 4 baseline speed, 32px clean-room toolbar iconography, and optional Liquid Glass mode.
colors:
  cobalt-primary: "#1B6EC2"
  cobalt-deep: "#14569A"
  cobalt-highlight: "#42A5F5"
  cobalt-soft: "#CFE8FF"
  cobalt-ink: "#0C4486"
  segment-blue-hi: "#42A5F5"
  segment-blue-lo: "#1565C0"
  transfer-green: "#16A34A"
  transfer-green-deep: "#15803D"
  transfer-green-highlight: "#4ADE80"
  transfer-green-tint: "#DCFCE7"
  pause-gold: "#D97706"
  pause-gold-deep: "#B45309"
  pause-gold-tint: "#FEF3C7"
  pause-gold-ink: "#92400E"
  alert-red: "#D93025"
  grabber-cyan: "#0891B2"
  limiter-violet: "#7C3AED"
  folder-gold: "#FACC15"
  surface-white: "#FFFFFF"
  window-light: "#F0F4F8"
  toolbar-top: "#FAFCFF"
  toolbar-bottom: "#E0EAF6"
  track-cool: "#E7EEF6"
  border-slate: "#C6D2E0"
  muted-slate: "#586676"
  charcoal-text: "#141C26"
  dark-window: "#1E2024"
  dark-surface: "#181A1D"
  dark-accent: "#4DA3FF"
typography:
  title:
    fontFamily: "Segoe UI, Tahoma, sans-serif"
    fontSize: "15px"
    fontWeight: 700
    lineHeight: 1.3
    letterSpacing: "-0.01em"
  body:
    fontFamily: "Segoe UI, Tahoma, sans-serif"
    fontSize: "13px"
    fontWeight: 400
    lineHeight: 1.4
    letterSpacing: "0em"
  label:
    fontFamily: "Segoe UI, Tahoma, sans-serif"
    fontSize: "12px"
    fontWeight: 600
    lineHeight: 1.3
    letterSpacing: "0em"
  data:
    fontFamily: "Segoe UI, Tahoma, sans-serif"
    fontSize: "11px"
    fontWeight: 600
    lineHeight: 1.25
    letterSpacing: "0em"
rounded:
  none: "0px"
  sm: "4px"
  md: "6px"
  pill: "999px"
spacing:
  xs: "4px"
  sm: "8px"
  md: "12px"
  lg: "16px"
  pane-split: "204px"
components:
  button-primary:
    backgroundColor: "{colors.cobalt-primary}"
    textColor: "{colors.surface-white}"
    typography: "{typography.label}"
    rounded: "{rounded.sm}"
    padding: "5px 11px"
  button-primary-hover:
    backgroundColor: "{colors.cobalt-deep}"
    textColor: "{colors.surface-white}"
  toolbar-button:
    backgroundColor: "{colors.window-light}"
    textColor: "{colors.charcoal-text}"
    typography: "{typography.label}"
    rounded: "{rounded.sm}"
    padding: "4px 6px"
  status-badge-ok:
    backgroundColor: "{colors.transfer-green-tint}"
    textColor: "{colors.transfer-green-deep}"
    typography: "{typography.data}"
    rounded: "{rounded.pill}"
    padding: "2px 9px"
  status-badge-warn:
    backgroundColor: "{colors.pause-gold-tint}"
    textColor: "{colors.pause-gold-deep}"
    typography: "{typography.data}"
    rounded: "{rounded.pill}"
    padding: "2px 9px"
  input-field:
    backgroundColor: "{colors.surface-white}"
    textColor: "{colors.charcoal-text}"
    typography: "{typography.body}"
    rounded: "{rounded.sm}"
    height: "22px"
  overall-bar:
    backgroundColor: "{colors.track-cool}"
    textColor: "{colors.cobalt-ink}"
    rounded: "{rounded.none}"
    height: "20px"
  segment-bar:
    backgroundColor: "{colors.track-cool}"
    textColor: "{colors.cobalt-ink}"
    rounded: "{rounded.none}"
    height: "22px"
---

# Design System: OpenDM

## Overview

**Creative North Star: "The Classic Cobalt Workbench"**

OpenDM is built as a classic Windows desktop download workbench where users migrating from traditional download managers immediately recognize the command ribbon, category tree, tabular queue, multi-segment progress dialog, and file-info card. Neutral silver-blue (light) and dark-charcoal (dark) surfaces frame dense multi-column telemetry while clean-room procedural GDI vectors deliver crisp, shaded iconography with zero proprietary assets or external DLLs.

The visual system operates across two hardware-aware tiers so legacy Intel Pentium 4 systems and modern Windows 11 machines share one coherent identity. Classic docked chrome (`liquid_glass = false`) is active by default for immediate crisp familiarity and near-zero CPU draw. On Windows 10/11 machines, users can enable **Liquid Glass** in Options for frosted translucent toolbar styling, DWM rounded window borders, and blurred extension overlays.

**Key Characteristics:**
- Classic Windows download-manager workbench anatomy: `62px` top command toolbar (`32px` shaded icons + bottom labels), symmetrical `"Categories"` left header (`204px`) + right `Search...` bar, sortable `8`-column queue `ListView` with `16px` file-type icons, and 3-tab multi-segment progress window.
- Clean-room `4×4` supersampled GDI iconography (`32px` toolbar, `16px` tree/row file icons, `48px` `Download File Info` preview bitmap) scaling cleanly via PerMonitorV2 `scale_dpi`.
- High-contrast semantic status signaling (`Complete`, `Downloading`, `Paused`, `Error`, `Queued`) with inline progress bars directly inside table status cells and double-buffered glossy Cobalt Blue progress widgets (`OpenDM_OverallBar` and `OpenDM_SegBar`).
- **Two-tier progressive depth**: crisp classic docked chrome by default, optional GPU-accelerated Liquid Glass toggle (`dwmapi`), full `Light / Dark / System` theme support, and `English / Tiếng Việt` UI localization.

## Colors

OpenDM pairs neutral silver-blue (`#F0F4F8`) light chrome and neutral dark charcoal (`#1E2024`) dark chrome with Cobalt Blue action/progress accents and semantic status hues.

### Primary
- **Cobalt Primary** (`#1B6EC2`): Primary brand accent, `Start Download` / extension CTAs, active inline progress fill, and Floating Drop Target badge (Dark mode: `#4DA3FF`).
- **Cobalt Deep** (`#14569A` / Dark: `#2E85E6`): Button hover states and deeper capsule gradient stop.
- **Cobalt Soft** (`#CFE8FF` / Dark: `#1C3A5C`): Inline progress fill inside active `Downloading` table cells and active tree selection tint.
- **Cobalt Ink** (`#0C4486` / Dark: `#93CCFF`): High-contrast text painted inside active table status cells and custom progress widgets.
- **Segment Blue** (`#42A5F5` highlight -> `#1565C0` base; Dark: `#56B2FF` -> `#1D76D6`): Glossy two-tone fill for active connection segments inside `OpenDM_OverallBar` and `OpenDM_SegBar`.

### Secondary
- **Transfer Green** (`#16A34A` base / `#4ADE80` top highlight): Completed download overall fill, completed segment bars, and `Resume` / `Start Queue` icons.
- **Transfer Green Deep** (`#15803D` / tint `#DCFCE7`): `Complete` table status text, checksum `MATCHED!` feedback, and native-host connected badge.
- **Pause Gold** (`#D97706` / deep `#B45309` / tint `#FEF3C7` / ink `#92400E`): `Stop` toolbar glyph, `Paused` table bars, and host-offline warning pills.
- **Alert Red** (`#D93025` / Dark: `#F87171`): `Stop All`, `Delete`, `Stop Queue` glyphs, speedometer needle, `Error` status text, and checksum mismatches.
- **Grabber Cyan** (`#0891B2`), **Limiter Violet** (`#7C3AED`), **Folder Gold** (`#FACC15`): Utility toolbar glyphs (`Site Grabber`, `Speed Limit`) and category folder icons.

### Neutral
- **Surface White** (`#FFFFFF` / Dark: `#181A1D`): Queue `ListView`, category `TreeView`, tab interiors, and dialog inputs.
- **Window Light** (`#F0F4F8` / Dark: `#1E2024`): Classic workbench background, dialog surfaces, and extension popup canvas.
- **Toolbar Gradient** (`#FAFCFF` -> `#EEF4FB` -> `#E0EAF6` light; `#2C2F34` -> `#25282D` -> `#202327` dark): Subtle docked classic toolbar backdrop with `1px` bottom border (`#C2D2E4` / `#3A3F46`).
- **Track Cool** (`#E7EEF6` / Dark: `#262B32`): Progress bar tracks and table structural separators.
- **Border Slate** (`#C6D2E0` / Dark: `#383D45`): Splitter line, group outlines, and `OpenDM_OverallBar` / `OpenDM_SegBar` `1px` frames (`#B0C2D6` / `#424B58`).
- **Charcoal Text** (`#141C26` / Dark: `#E8EDF3`) and **Muted Slate** (`#586676` / Dark: `#94A0AF`): Primary table/form copy and secondary telemetry keys.

## Typography

- **UI & Body Font:** `Segoe UI` (`NONCLIENTMETRICS` message font on Windows; `Segoe UI, Tahoma, sans-serif` in extension).
- **Tabular Numeric Alignment:** Size, Time Left, and Transfer Rate columns right-align (`LVCFMT_RIGHT`); Queue (`Q`) and connection index (`N.`) center-align (`LVCFMT_CENTER`) to prevent horizontal jitter during live updates.

## Layout

- **Main Workbench (`1080×640` at `96 DPI`, scaled via `scale_dpi`)**:
  - Top native menu bar (`Tasks`, `File`, `Downloads`, `View`, `Help`).
  - Single-row `OpenDM_GlassToolbar` (`62px` classic / `68px` Liquid Glass) featuring `32×32` clean-room icons (`60px` item width, `4px` rounded hover frames, vertical divider).
  - Symmetrical sub-toolbar strip (`28px`): left `Categories` / `Danh mục` header (`204px`) aligned with the right quick `Search...` bar.
  - Split-pane body (`204px` default left `TreeView` + `5px` splitter + `8`-column `ListView` with `16×16` per-row file-type icons) + bottom status bar.
- **Progress Window (`494×270` collapsed / `494×482` expanded)**:
  - Two-column bold-key / value telemetry grid (`File:`, `URL:`, `File size:`, `Downloaded:`, `Transfer rate:`, `Time left:`, `Resume capability:`, `Status:`).
  - Double-buffered glossy `OpenDM_OverallBar` (`20px` tall) with centered percentage text, `Hide/Show details` + `Pause/Resume` + `Cancel` row, expandable `22px` multi-segment `OpenDM_SegBar`, live speed sparkline with `50%` horizontal reference line, and 5-column connection list.
- **Download File Info Dialog (`594×182`, or `594×214` for media streams)**:
  - URL, Category, Format/Quality (when media stream), Save As, Description on the left; dynamically updated `48×48` procedural file-type icon and size/format summary panel on the right.
- **Extension Popup & Media Overlay**:
  - `348px` fixed-width popup and floating corner download pill unified on `#1B6EC2` Cobalt Blue / `#4DA3FF` Dark tokens.

## Clean-Room & Performance Guardrails

- **Do** generate every toolbar, tree, file-type, and inline SVG icon procedurally — never bundle external bitmaps or proprietary trademarks.
- **Do** free all dynamically allocated GDI `HBITMAP` / `HIMAGELIST` handles on window destruction and rebuild DPI-scaled resources cleanly on `WM_DPICHANGED`.
- **Don't** introduce external GUI frameworks or non-Windows DLL dependencies that break Intel Pentium 4 SSE2 compatibility or raise idle footprint.
