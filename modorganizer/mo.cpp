#include "mo.h"

#include <set>

#include <modelutils.h>
#include <modlistsortproxy.h>

QString settingName(const QString& section, const QString& key) {
	static const auto func = reinterpret_cast<QString*(__cdecl*)(QString*, const QString*, const QString*)>(
		Utils::base() + offsets::settingName);
	QString ret;
	func(&ret, &section, &key);
	return ret;
}

ModInfo::Ptr ModInfo::getByName(const QString& name) {
	static const auto func = reinterpret_cast<uint32_t(__cdecl*)(ModInfo::Ptr*, const QString*)>(
		Utils::base() + offsets::ModInfo::getByName);
	ModInfo::Ptr ret;
	func(&ret, &name);
	return ret;
}

unsigned int ModInfo::getIndex(const QString& name) {
	static const auto func =
		reinterpret_cast<uint32_t(__cdecl*)(const QString*)>(Utils::base() + offsets::ModInfo::getIndex);
	return func(&name);
}

ModInfo::Ptr ModInfo::getByIndex(unsigned int index) {
	static const auto func =
		reinterpret_cast<uint32_t(__cdecl*)(ModInfo::Ptr*, uint32_t)>(Utils::base() + offsets::ModInfo::getByIndex);
	ModInfo::Ptr ret;
	func(&ret, index);
	return ret;
}

unsigned int ModInfo::getNumMods() {
	static const auto func = reinterpret_cast<uint32_t(__cdecl*)()>(Utils::base() + offsets::ModInfo::getNumMods);
	return func();
}

void ModList::changeModPriority(int sourceIndex, int newPriority) {
	static const auto func =
		reinterpret_cast<void(__thiscall*)(ModList*, int, int)>(Utils::base() + offsets::ModList::changeModPriority);
	func(this, sourceIndex, newPriority);
}

MOBase::IModInterface* ModList::getMod(const QString& name) const {
	static const auto func = reinterpret_cast<MOBase::IModInterface*(__thiscall*)(const ModList*, const QString*)>(
		Utils::base() + offsets::ModList::getMod);
	return func(this, &name);
}

ModListDropInfo::ModListDropInfo(const QMimeData* mimeData, OrganizerCore& core) {
	static const auto func =
		reinterpret_cast<ModListDropInfo*(__thiscall*)(ModListDropInfo*, const QMimeData*, OrganizerCore*)>(
			Utils::base() + offsets::ModListDropInfo::ModListDropInfo);
	func(this, mimeData, &core);
}

bool ModListDropInfo::isValid() const {
	return isLocalFileDrop() || isModDrop() || isDownloadDrop() || m_url.isLocalFile();
}
bool ModListDropInfo::isLocalFileDrop() const { return !m_localUrls.empty(); }
bool ModListDropInfo::isModDrop() const { return !m_rows.empty(); }
bool ModListDropInfo::isDownloadDrop() const { return m_download != -1; }
bool ModListDropInfo::isExternalArchiveDrop() const {
	return m_url.isLocalFile() && QFileInfo(m_url.toLocalFile()).isFile();
}
bool ModListDropInfo::isExternalFolderDrop() const {
	return m_url.isLocalFile() && QFileInfo(m_url.toLocalFile()).isDir();
}

bool ModListView::hasCollapsibleSeparators() const {
	static const auto func = reinterpret_cast<bool(__thiscall*)(const ModListView*)>(
		Utils::base() + offsets::ModListView::hasCollapsibleSeparators);
	return func(this);
}

void ModListView::setOverwriteMarkers(const QModelIndexList& indexes) {
	static const auto func = reinterpret_cast<void(__thiscall*)(const ModListView*, const QModelIndexList*)>(
		Utils::base() + offsets::ModListView::setOverwriteMarkers);
	func(this, &indexes);
}

bool ModListView::isFilterActive() const { return m_sortProxy && m_sortProxy->isFilterActive(); }
Qt::SortOrder ModListView::sortOrder() const { return m_sortProxy ? m_sortProxy->sortOrder() : Qt::AscendingOrder; }

int ModListView::sortColumn() const { return m_sortProxy ? m_sortProxy->sortColumn() : -1; }

ModListViewActions& ModListView::actions() const { return *m_actions; }

void ModListView::scrollToAndSelect(const QModelIndex& index) { scrollToAndSelect(QModelIndexList{index}); }

void ModListView::scrollToAndSelect(const QModelIndexList& indexes, const QModelIndex& current) {
	static const auto func =
		reinterpret_cast<void(__thiscall*)(const ModListView*, const QModelIndexList*, const QModelIndex*)>(
			Utils::base() + offsets::ModListView::scrollToAndSelect);
	func(this, &indexes, &current);
}

QModelIndex ModListView::indexModelToView(const QModelIndex& index) const {
	return MOShared::indexModelToView(index, this);
}

QModelIndexList ModListView::indexModelToView(const QModelIndexList& index) const {
	return MOShared::indexModelToView(index, this);
}

void ModListViewActions::createEmptyMod(const QModelIndex& index) const {
	static const auto func = reinterpret_cast<void(__thiscall*)(const ModListViewActions*, const QModelIndex*)>(
		Utils::base() + offsets::ModListViewActions::createEmptyMod);
	func(this, &index);
}

void ModListViewActions::createSeparator(const QModelIndex& index) const {
	static const auto func = reinterpret_cast<void(__thiscall*)(const ModListViewActions*, const QModelIndex*)>(
		Utils::base() + offsets::ModListViewActions::createSeparator);
	func(this, &index);
}

void ModListViewActions::installMod(const QString& archivePath, const QModelIndex& index) const {
	static const auto func =
		reinterpret_cast<void(__thiscall*)(const ModListViewActions*, const QString*, const QModelIndex*)>(
			Utils::base() + offsets::ModListViewActions::installMod);
	func(this, &archivePath, &index);
}

int Profile::getModPriority(unsigned int index) const {
	static const auto func = reinterpret_cast<int32_t(__thiscall*)(const Profile*, uint32_t)>(
		Utils::base() + offsets::Profile::getModPriority);
	return func(this, index);
}

void PluginList::highlightPlugins(
	const std::vector<unsigned int>& modIndices, const MOShared::DirectoryEntry& directoryEntry) {
	static const auto func = reinterpret_cast<void(__thiscall*)(PluginList*, const std::vector<uint32_t>*,
		const MOShared::DirectoryEntry*)>(Utils::base() + offsets::PluginList::highlightPlugins);
	func(this, &modIndices, &directoryEntry);
}

Settings& OrganizerCore::settings() { return m_Settings; }

PluginList* OrganizerCore::pluginList() { return &m_PluginList; }

ModList* OrganizerCore::modList() { return &m_ModList; }

InstallationManager* OrganizerCore::installationManager() { return &m_InstallationManager; }

MOBase::IModInterface* OrganizerCore::createMod(MOBase::GuessedValue<QString>& name) {
	static const auto func =
		reinterpret_cast<MOBase::IModInterface*(__thiscall*)(OrganizerCore*, MOBase::GuessedValue<QString>*)>(
			Utils::base() + offsets::OrganizerCore::createMod);
	return func(this, &name);
}

ModInfo::Ptr OrganizerCore::installDownload(int index, int priority) {
	static const auto func = reinterpret_cast<ModInfo::Ptr*(__thiscall*)(OrganizerCore*, ModInfo::Ptr*, int, int)>(
		Utils::base() + offsets::OrganizerCore::installDownload);
	ModInfo::Ptr ret;
	func(this, &ret, index, priority);
	return ret;
}

ModInfo::Ptr OrganizerCore::installArchive(const QString& archivePath, int priority, bool reinstallation,
	ModInfo::Ptr currentMod, const QString& initModName) {
	static const auto func = reinterpret_cast<ModInfo::Ptr*(__thiscall*)(OrganizerCore*, ModInfo::Ptr*, const QString*,
		int, bool, ModInfo::Ptr*, const QString*)>(Utils::base() + offsets::OrganizerCore::installArchive);
	ModInfo::Ptr ret;
	func(this, &ret, &archivePath, priority, reinstallation, &currentMod, &initModName);
	return ret;
}

void OrganizerCore::refresh(bool saveChanges) {
	static const auto func =
		reinterpret_cast<void(__thiscall*)(OrganizerCore*, bool)>(Utils::base() + offsets::OrganizerCore::refresh);
	func(this, saveChanges);
}

QVariant PluginSettings::persistent(const QString& pluginName, const QString& key, const QVariant& def) const {
	static const auto func = reinterpret_cast<QVariant*(__thiscall*)(const PluginSettings*, QVariant*, const QString*,
		const QString*, const QVariant*)>(Utils::base() + 0x24bc50);
	QVariant ret;
	func(this, &ret, &pluginName, &key, &def);
	return ret;
}

Settings& Settings::instance() {
	static const auto func = reinterpret_cast<Settings*(__cdecl*)()>(Utils::base() + offsets::Settings::instance);
	return *func();
}

ColorSettings& Settings::colors() { return m_Colors; }
const ColorSettings& Settings::colors() const { return m_Colors; }
InterfaceSettings& Settings::interface() { return m_Interface; }
const InterfaceSettings& Settings::interface() const { return m_Interface; }

QColor ColorSettings::idealTextColor(const QColor& rBackgroundColor) {
	static const auto func = reinterpret_cast<QColor*(__cdecl*)(QColor*, const QColor*)>(
		Utils::base() + offsets::ColorSettings::idealTextColor);
	QColor ret;
	func(&ret, &rBackgroundColor);
	return ret;
}

QColor ColorSettings::modlistContainsPlugin() const {
	return get<QColor>(m_Settings, "Settings", "containsPluginColor", QColor(0, 0, 255, 64));
}
QColor ColorSettings::modlistOverwritingLoose() const {
	return get<QColor>(m_Settings, "Settings", "overwritingLooseFilesColor", QColor(255, 0, 0, 64));
}
QColor ColorSettings::modlistOverwrittenLoose() const {
	return get<QColor>(m_Settings, "Settings", "overwrittenLooseFilesColor", QColor(0, 255, 0, 64));
}
QColor ColorSettings::modlistOverwritingArchive() const {
	return get<QColor>(m_Settings, "Settings", "overwritingArchiveFilesColor", QColor(255, 0, 255, 64));
}
QColor ColorSettings::modlistOverwrittenArchive() const {
	return get<QColor>(m_Settings, "Settings", "overwrittenArchiveFilesColor", QColor(0, 255, 255, 64));
}
std::optional<QColor> ColorSettings::previousSeparatorColor() const {
	const auto c = getOptional<QColor>(m_Settings, "General", "previousSeparatorColor");
	if (c && c->isValid()) {
		return c;
	}

	return {};
}

bool InterfaceSettings::collapsibleSeparatorsHighlightTo() const {
	return get<bool>(m_Settings, "Settings", "collapsible_separators_conflicts_to", true);
}
bool InterfaceSettings::collapsibleSeparatorsHighlightFrom() const {
	return get<bool>(m_Settings, "Settings", "collapsible_separators_conflicts_from", true);
}
bool InterfaceSettings::collapsibleSeparatorsIcons(int column) const {
	return get<bool>(m_Settings, "Settings", QString("collapsible_separators_icons_%1").arg(column), true);
}

QString FileDialogMemory::getOpenFileName(const QString& dirID, QWidget* parent, const QString& caption,
	const QString& dir, const QString& filter, QString* selectedFilter, QFileDialog::Options options) {
	static const auto func = reinterpret_cast<QString*(__cdecl*)(QString*, const QString*, QWidget*, const QString*,
		const QString*, const QString*, QString*, QFileDialog::Options)>(
		Utils::base() + offsets::FileDialogMemory::getOpenFileName);
	QString ret;
	func(&ret, &dirID, parent, &caption, &dir, &filter, selectedFilter, options);
	return ret;
}
