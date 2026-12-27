# Changelog

## v1.1.0

Internal revision: `4.6.3d.2tjy.5rc2`  
Target: Mod Organizer 2.5.2 (Windows x64)

### Added

- Up to five supported sub-separator nesting levels in both editions.
- Profile-specific enable/disable controls for sub-separators.
- Hierarchy recovery review when the current native list matches a saved
  checkpoint, and guidance when no matching hierarchy is known.
- A redesigned four-page Quick Settings menu with search, page reset,
  per-setting reset, customizable keybinds and presets.

### Improved

- Separator ownership and branch movement, including preservation of
  unrelated mods and reversible organizational operations.
- Existing deeper hierarchy remains representable when the creation depth
  limit is lowered.
- Direct item counts sit beside separator names. Empty counts are hidden
  and the suffix yields when there is insufficient room.
- Simplified context-menu wording and appearance.

### Fixed / addressed

- Internal mod-list drag and drop while a filter is active is rejected by
  preview and drop-entry guards.
- Focus restoration after certain native creation/refresh operations.
- Version-status icon propagation through nested separator headers.
- Context-menu positioning near screen boundaries.
- Selection count contrast handling across light and dark styles.
  Third-party styles can still supply poor whole-row selection contrast.

### Compatibility and upgrade

This revision is scoped to MO2 2.5.2. Keep a full instance backup when
upgrading. Focused RC2 smoke tests supported core behavior in both editions;
they did not establish full regression coverage, public-v1.0.0 upgrade
compatibility or rollback qualification.

## v1.0.0

Initial public release of MO2 Essentials.
