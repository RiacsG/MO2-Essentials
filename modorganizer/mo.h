#pragma once

#include <cstddef>
#include <cstdint>

#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
using NTSTATUS = LONG;

class QComboBox;
class QPushButton;

#include <filedialogmemory.h>
#include <modinfo.h>
#include <modlist.h>
#include <modlistbypriorityproxy.h>
#include <modlistcontextmenu.h>
#include <modlistdropinfo.h>
#include <modlistview.h>
#include <modlistviewactions.h>
#include <organizercore.h>
#include <pluginlistview.h>
#include <profile.h>
#include <settingsutilities.h>

namespace Utils {
inline uintptr_t base() { return (uintptr_t)GetModuleHandle(nullptr); }
} // namespace Utils

namespace offsets {

constexpr ptrdiff_t settingName = 0x275640;

namespace ModInfo {
	constexpr ptrdiff_t getByName = 0x13c0a0;
	constexpr ptrdiff_t getByIndex = 0x13bbd0;
	constexpr ptrdiff_t getIndex = 0x13c120;
	constexpr ptrdiff_t getNumMods = 0x13c1e0;
} // namespace ModInfo

namespace ModList {
	constexpr ptrdiff_t changeModPriority = 0x17e390;
	constexpr ptrdiff_t getMod = 0x1824d0;
} // namespace ModList

namespace ModListByPriorityProxy {
	constexpr ptrdiff_t buildTree = 0x1894e0;
	constexpr ptrdiff_t canDropMimeData = 0x1897a0;
	constexpr ptrdiff_t dropMimeData = 0x189e30;
} // namespace ModListByPriorityProxy

namespace ModListDropInfo {
	constexpr ptrdiff_t ModListDropInfo = 0x192990;
}

namespace ModListGlobalContextMenu {
	constexpr ptrdiff_t ModListGlobalContextMenu = 0x18c590;
	constexpr ptrdiff_t populate = 0x191370;
} // namespace ModListGlobalContextMenu

namespace ModListStyledItemDelegate {
	constexpr ptrdiff_t paint = 0x19fbd0;
}

namespace ModListView {
	constexpr ptrdiff_t conflictFlags = 0x19a9f0;
	constexpr ptrdiff_t contents = 0x19afe0;
	constexpr ptrdiff_t drawBranches = 0x19be10;
	constexpr ptrdiff_t hasCollapsibleSeparators = 0x19c520;
	constexpr ptrdiff_t markerColor = 0x19d000;
	constexpr ptrdiff_t modFlags = 0x19d600;
	constexpr ptrdiff_t mousePressEvent = 0x19dbf0;
	constexpr ptrdiff_t mouseReleseEvent = 0x19de00;
	constexpr ptrdiff_t refreshExpandedItems = 0x1a0890;
	constexpr ptrdiff_t refreshMarkersAndPlugins = 0x1a0c40;
	constexpr ptrdiff_t scrollToAndSelect = 0x1a1220;
	constexpr ptrdiff_t setOverwriteMarkers = 0x1a1ac0;
	constexpr ptrdiff_t visualRect = 0x1a40e0;
	constexpr ptrdiff_t onExternalFolderDropped = 0x19ed60;
} // namespace ModListView

namespace ModListViewActions {
	constexpr ptrdiff_t createEmptyMod = 0x1a6fa0;
	constexpr ptrdiff_t createSeparator = 0x1a7530;
	constexpr ptrdiff_t findInstallPriority = 0x1aa7d0;
	constexpr ptrdiff_t installMod = 0x1ab1d0;
} // namespace ModListViewActions

namespace OrganizerCore {
	constexpr ptrdiff_t createMod = 0x1d4aa0;
	constexpr ptrdiff_t installArchive = 0x1da150;
	constexpr ptrdiff_t installDownload = 0x1da470;
	constexpr ptrdiff_t refresh = 0x1e33b0;
} // namespace OrganizerCore

namespace PluginList {
	constexpr ptrdiff_t highlightPlugins = 0x1ff080;
}

namespace Profile {
	constexpr ptrdiff_t getModPriority = 0x219e70;
} // namespace Profile

namespace Settings {
	constexpr ptrdiff_t instance = 0x24a780;
}

namespace ColorSettings {
	constexpr ptrdiff_t idealTextColor = 0x249d60;
}

namespace FileDialogMemory {
	constexpr ptrdiff_t getOpenFileName = 0xb88a0;
}

} // namespace offsets
