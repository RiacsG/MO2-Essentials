# MO2 Essentials

A quality-of-life plugin for Mod Organizer 2, built around organization, a familiar workflow, and responsiveness.

## Features

- Collapsible sub-separators and group selection.
- Keyboard shortcuts for nesting, detachment, Undo/Redo, collapse and focus.
- Batch separator operations, profile-specific organization and optional automatic adoption.
- Improved separator drag-and-drop targeting with optional direct nesting.
- Customizable hierarchy guides, Quick Settings and visual presets.

## Compatibility

Version 1.0.0 was developed and manually tested with **Mod Organizer 2.5.2 (Windows x64)**. Other MO2 versions are not qualified; the plugin relies on version-specific native interfaces. Extremely large mod lists have not been comprehensively qualified.

## Installation

1. Close MO2 and back up your profile and existing plugin DLLs.
2. Download the Normal ZIP from the Releases section, not GitHub's automatic source archive.
3. Extract the ZIP into the MO2 installation directory containing `ModOrganizer.exe`, so `plugins/MO2_essentials.dll` is installed there.
4. Do not run the original Sub-Separator DLL and MO2 Essentials together. Install only one edition at a time.
5. Launch MO2. The plugin uses familiar defaults; customize it through Quick Settings or plugin settings.

## Diagnostic Edition

Use the Diagnostic edition only to investigate a problem. It replaces the Normal DLL and records detailed local operation traces in `%TEMP%` (`MO2_Essentials_Diagnostic_*.log`). Logs may contain mod names and organizational details. Review them before sharing. Close MO2 before switching editions, and return to Normal for everyday use.

## Reporting issues

Please use the GitHub Issues tab or the Nexus Bugs section rather than private messages. Include MO2 version, Essentials version, edition, steps to reproduce and relevant settings. Share diagnostic logs only when appropriate, after reviewing their contents.

## Source and license

Public version **1.0.0** corresponds to internal revision **4.6.3d.2tjo**. Both editions use the same source with compile-time diagnostic tracing enabled or disabled. The final pre-publication rebuild omits the absolute developer PDB path. See [BUILD.md](BUILD.md), [CREDITS.md](CREDITS.md), [CHANGES.md](CHANGES.md) and [LICENSE](LICENSE).

MO2 Essentials is a modified work based on goldghoti's Sub-Separator plugin and is distributed under GNU GPL version 3. No warranty is provided, as described in the license.
