# MO2 Essentials

Extended separator organization for **Mod Organizer 2.5.2**.

MO2 Essentials v1.1.0 expands the left-pane separator hierarchy with nested
groups, reversible organization, familiar MO2 interactions and customizable
visual guides. Both editions use the same hierarchy depth limit.

## Download

Use the release assets for the edition you want.

| Download | Intended use |
| --- | --- |
| Normal | Everyday use, without Essentials diagnostic tracing |
| Diagnostic | Investigating and reporting reproducible issues |
| Source | Reviewing or building the plugin from source |

The public release label is v1.1.0. In this package the internal build revision
is `4.6.3d.2tjy.5rc2`. MO2's current plugin metadata version remains 0.4.4.
These are separate version identifiers.

## Highlights

- Up to five sub-separator levels. The default limit for new nesting is one.
- Nest and detach individual separator branches, with their mods.
- Undo and Redo for supported organizational operations.
- Profile-specific sub-separator suspension and restoration of compatible groups.
- Hierarchy recovery notices with review and confirmation before applying a match.
- Quick Settings with Visual Layout, Organization, Keybinds and Advanced pages.
- Optional direct item counts next to separator names, hiding empty counts.
  Each nested separator counts as one direct child.
- Adjustable hierarchy guides, indentation, markers, presets and setting resets.

## Compatibility

Requires **MO2 2.5.2 on Windows (x64)**. Other versions, including 2.5.3 beta
builds, are outside this revision's supported host version. No game plugin is
installed by this utility.

## Install / update

1. Fully close MO2.
2. Back up your entire MO2 instance and data, including its settings, all
   profiles, mod lists, separator metadata, migration markers and the previous
   plugin.
3. Extract the selected binary ZIP into the MO2 program folder that contains
   `ModOrganizer.exe`. The archive contains `plugins/MO2_essentials.dll`.
4. Make sure you have only one copy of MO2 Essentials and no conflicting older
   Sub-Separator DLL loaded.
5. Test in a separate disposable MO2 instance with independent profile data
   and verified paths first. Check that your order and separator hierarchy
   are intact before applying the update to your live instance.

Download one binary edition at a time. To switch editions, close MO2 and
replace the same DLL. A Source ZIP is for developers and is not a game mod.

For an upgrade from v1.0.0, retain a complete pre-upgrade backup. Upgrade and
rollback qualification for the released changes is incomplete. For rollback,
close MO2 and restore the earlier DLL together with a consistent matching
pre-upgrade instance and profile state. Avoid pairing older plugin code with
newly written hierarchy state.

## Default keyboard shortcuts

| Shortcut | Action |
| --- | --- |
| Ctrl+Alt+S | Nest Under Previous Separator |
| Ctrl+Alt+D | Detach with Mods |
| Ctrl+Z | Undo |
| Ctrl+R | Redo |
| G | Collapse all separators |
| Shift+G | Collapse other separators |

Open the MO2 Essentials Quick Settings cog beside the native list-options
button above the left mod list for customization. If the cog is unavailable,
check that the plugin is enabled in MO2 Settings → Plugins and use its native
plugin settings there as a fallback. Use the Quick Settings Keybinds page to
inspect or change shortcuts.
Lowering the depth limit preserves existing deeper groups. Disabling
sub-separators temporarily shows the native flat separator organization.

## Reporting an issue

Include your MO2 version, release revision, edition, affected operation, and
steps to reproduce the issue. A disposable profile is recommended for testing.
Diagnostic traces are stored in the Windows temporary folder with names
beginning `MO2_Essentials_Diagnostic_`. Review logs for private information
before deciding whether to share anything. Use the Normal edition for routine
use.

## Source and license

See [BUILD.md](BUILD.md), [CHANGES.md](CHANGES.md) and [CREDITS.md](CREDITS.md).
The source is licensed under the GNU General Public License, version 3, as
provided in [LICENSE](LICENSE). See `SOURCE-MANIFEST.sha256` for hashes of the
files in this source distribution.
