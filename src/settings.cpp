#include "settings.h"
#include "debugtrace.h"

#include <QObject>
#include <QCoreApplication>
#include <QVariantMap>
#include <QDir>
#include <QCryptographicHash>
#include <QSettings>
#include <QFileInfo>
#include <QUuid>
#include <algorithm>

#include <imoinfo.h>
#include <log.h>
#include <pluginsetting.h>

#include <mo.h>

#include "plugin.h"

namespace SubSeparator {

namespace {
QString legacyKey(const QString& path, const QString& field) {
    const auto normalized = QDir::cleanPath(QDir::fromNativeSeparators(path)).toCaseFolded();
    const auto hash = QCryptographicHash::hash(normalized.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringLiteral("profile042_") + QString::fromLatin1(hash) + QStringLiteral("_") + field;
}
QString metadataPath(const QString& path) {
    return QDir(path).filePath(QStringLiteral("SubSeparator.ini"));
}
QString separatorId(const QSharedPointer<ModInfo>& mod) {
    const auto key = QStringLiteral("separatorId043");
    auto id = mod->pluginSetting(Plugin::METADATA_NAMESPACE, key, QString()).toString();
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        mod->setPluginSetting(Plugin::METADATA_NAMESPACE, key, id);
    }
    return id;
}
QString valueKey(const QSharedPointer<ModInfo>& mod, const QString& field) {
    return QStringLiteral("separators/") + separatorId(mod) + QStringLiteral("/") + field;
}
void migrateProfile(const QString& path, bool allowLegacy) {
    if (path.isEmpty() || !QDir(path).exists() || ModInfo::getNumMods() == 0) return;
    QSettings file(metadataPath(path), QSettings::IniFormat);
    if (file.value(QStringLiteral("schema"), 0).toInt() == 1) return;
    for (unsigned int i = 0; i < static_cast<unsigned int>(ModInfo::getNumMods()); ++i) {
        const auto mod = ModInfo::getByIndex(i);
        if (!mod || !mod->isSeparator()) continue;
        for (const auto& field : {QStringLiteral("nest"), QStringLiteral("ownershipSize041")}) {
            const int fallback = field == QStringLiteral("nest") ? 0 : -1;
            const auto old = allowLegacy ? mod->pluginSetting(Plugin::METADATA_NAMESPACE, legacyKey(path, field), QVariant()) : QVariant();
            const auto value = old.isValid() ? old : (allowLegacy ?
                mod->pluginSetting(Plugin::METADATA_NAMESPACE, field, fallback) : QVariant(fallback));
            file.setValue(valueKey(mod, field), value);
        }
    }
    file.setValue(QStringLiteral("schema"), 1);
    file.sync();
}
QString activePath() { return Settings::instance().m_organizer.profilePath(); }
QString migrationMarker(const QString& path) {
    QDir parent(path); parent.cdUp();
    return parent.filePath(QStringLiteral(".SubSeparator043-migrated.ini"));
}
void ensureProfile(const QString& path) {
    if (path.isEmpty()) return;
    QSettings marker(migrationMarker(path), QSettings::IniFormat);
    migrateProfile(path, !marker.value(QStringLiteral("complete"), false).toBool());
}
int readProfileValue(const QSharedPointer<ModInfo>& mod, const QString& field, int fallback, const QString& path) {
    if (!mod || !mod->isSeparator() || path.isEmpty()) return fallback;
    ensureProfile(path);
    QSettings file(metadataPath(path), QSettings::IniFormat);
    return file.value(valueKey(mod, field), fallback).toInt();
}
void writeProfileValue(const QSharedPointer<ModInfo>& mod, const QString& field, int value) {
    const auto path = activePath();
    if (!mod || !mod->isSeparator() || path.isEmpty() || !QDir(path).exists()) return;
    MO2_TRACE_SCOPE("writeProfileValue");
    MO2_TRACE(QStringLiteral("separator=%1 field=%2 value=%3").arg(mod->name()).arg(field).arg(value));
    ensureProfile(path);
    QSettings file(metadataPath(path), QSettings::IniFormat);
    file.setValue(valueKey(mod, field), value);
    file.sync();
}
}

void migrateExistingProfiles() {
    const auto path = activePath();
    if (path.isEmpty() || ModInfo::getNumMods() == 0) return;
    QSettings marker(migrationMarker(path), QSettings::IniFormat);
    if (marker.value(QStringLiteral("complete"), false).toBool()) return;
    QDir parent(path);
    if (!parent.cdUp()) return;
    for (const auto& name : parent.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const auto candidate = parent.filePath(name);
        if (QFileInfo::exists(QDir(candidate).filePath(QStringLiteral("modlist.txt"))))
            migrateProfile(candidate, true);
    }
    migrateProfile(path, true);
    marker.setValue(QStringLiteral("complete"), true);
    marker.sync();
}

QString pathForProfile(const QString& name) {
    const auto path = activePath();
    if (path.isEmpty() || name.isEmpty()) return {};
    QDir parent(path);
    if (!parent.cdUp()) return {};
    return parent.filePath(name);
}
int getNestForProfile(const QSharedPointer<ModInfo>& mod, const QString& path) {
    return std::max(0, readProfileValue(mod, QStringLiteral("nest"), 0, path));
}
int getMaxSizeForProfile(const QSharedPointer<ModInfo>& mod, const QString& path) {
    return readProfileValue(mod, QStringLiteral("ownershipSize041"), -1, path);
}
int getNest(const QSharedPointer<ModInfo>& mod) { return getNestForProfile(mod, activePath()); }
void setNest(const QSharedPointer<ModInfo>& mod, int nest) { writeProfileValue(mod, QStringLiteral("nest"), nest); }
int getMaxSize(const QSharedPointer<ModInfo>& mod) { return getMaxSizeForProfile(mod, activePath()); }
void setMaxSize(const QSharedPointer<ModInfo>& mod, int maxSize) { writeProfileValue(mod, QStringLiteral("ownershipSize041"), maxSize); }

// MO2 2.5.2 registers the name and loads its settings before calling init().
// The public API cannot read settings of an unregistered legacy plugin.
// Read only the old keys from the active instance INI, then write through
// MO2's own API. Never rename/delete the legacy storage or profile metadata.
bool Settings::migratePluginIdentity(MOBase::IOrganizer& organizer) {
    const auto marker = QStringLiteral("essentialsIdentityMigration1");
    try {
        if (organizer.persistent(Plugin::NAME, marker, false).toBool()) {
            MO2_TRACE(QStringLiteral("IDENTITY migration already complete"));
            return true;
        }
        const auto* app = QCoreApplication::instance();
        const auto dataPath = app ? app->property("dataPath").toString() : QString();
        if (dataPath.isEmpty() || !QDir::isAbsolutePath(dataPath) || !QDir(dataPath).exists()) {
            MO2_TRACE(QStringLiteral("IDENTITY migration failed: invalid instance data path"));
            return false;
        }
        const auto iniPath = QDir(dataPath).filePath(QStringLiteral("ModOrganizer.ini"));
        const QFileInfo iniInfo(iniPath);
        if (iniInfo.exists() && (!iniInfo.isFile() || !iniInfo.isReadable())) {
            MO2_TRACE(QStringLiteral("IDENTITY migration failed: instance INI inaccessible"));
            return false;
        }
        QSettings legacy(iniPath, QSettings::IniFormat);
        const auto oldPrefix = QStringLiteral("Plugins/") + QString::fromLatin1(Plugin::METADATA_NAMESPACE) + QStringLiteral("/");
        const auto newPrefix = QStringLiteral("Plugins/") + QString::fromLatin1(Plugin::NAME) + QStringLiteral("/");
        const auto oldEnabledKey = QStringLiteral("PluginPersistance/") + QString::fromLatin1(Plugin::METADATA_NAMESPACE) + QStringLiteral("/enabled");
        QVariantMap pending;
        // Only known, currently registered keys. Existing new-name values win.
        for (const auto& setting : pluginSetting()) {
            if (legacy.contains(newPrefix + setting.key)) continue;
            auto value = legacy.value(oldPrefix + setting.key);
            if (!value.isValid()) continue;
            if (!value.convert(setting.defaultValue.metaType())) {
                MO2_TRACE(QStringLiteral("IDENTITY skipped invalid legacy key=%1").arg(setting.key));
                continue; // Match MO2's handling of an invalid saved preference.
            }
            pending.insert(setting.key, value);
        }
        QVariant enabled;
        if (!organizer.persistent(Plugin::NAME, QStringLiteral("enabled"), QVariant()).isValid()) {
            enabled = legacy.value(oldEnabledKey, legacy.value(oldPrefix + QStringLiteral("enabled")));
            if (enabled.isValid() && !enabled.convert(QMetaType::fromType<bool>())) enabled = QVariant();
        }
        if (legacy.status() != QSettings::NoError) {
            MO2_TRACE(QStringLiteral("IDENTITY migration failed: instance INI read error"));
            return false;
        }
        // All reads are complete before writes. Existing new-name keys win,
        // including previously copied keys; legacy values are never removed.
        for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
            organizer.setPluginSetting(Plugin::NAME, it.key(), it.value());
            if (organizer.pluginSetting(Plugin::NAME, it.key()) != it.value()) return false;
            MO2_TRACE(QStringLiteral("IDENTITY migrated key=%1").arg(it.key()));
        }
        if (enabled.isValid()) {
            organizer.setPersistent(Plugin::NAME, QStringLiteral("enabled"), enabled, true);
            if (organizer.persistent(Plugin::NAME, QStringLiteral("enabled"), QVariant()) != enabled) return false;
        }
        organizer.setPersistent(Plugin::NAME, marker, true, true);
        const bool complete = organizer.persistent(Plugin::NAME, marker, false).toBool();
        MO2_TRACE(QStringLiteral("IDENTITY migration complete=%1 preferences=%2 enabled_copied=%3 metadata_namespace_unchanged=1")
            .arg(complete ? 1 : 0).arg(pending.size()).arg(enabled.isValid() ? 1 : 0));
        return complete;
    } catch (...) {
        MO2_TRACE(QStringLiteral("IDENTITY migration failed: exception"));
        return false;
    }
}

Settings::Settings(MOBase::IOrganizer& organizer) : m_organizer(organizer) {
	organizer.onPluginEnabled([this](auto* plugin) {
		if (plugin->name() == Plugin::NAME) {
            MO2_TRACE(QStringLiteral("SETTING plugin_enabled=1"));
			pluginStateChanged(true);
        }
	});
	organizer.onPluginDisabled([this](auto* plugin) {
		if (plugin->name() == Plugin::NAME) {
            MO2_TRACE(QStringLiteral("SETTING plugin_enabled=0"));
			pluginStateChanged(false);
        }
	});
	organizer.onPluginSettingChanged([this](auto plugin, auto key, auto oldValue, auto newValue) {
		if (plugin == Plugin::NAME) {
            if (key == keys::subIndentation) m_cachedSubIndentation = -1;
            if (key == keys::mainFade) m_cachedMainFade = -1;
            if (key == keys::guideTransition) m_cachedGuideTransition = -1;
            if (key == keys::mainFadeRange) m_cachedMainFadeRange = -1;
            if (key == keys::mainFadeLength) m_cachedMainFadeLength = -1;
            if (key == keys::mainIdentifier) m_cachedMainIdentifier = -1;
            if (key == keys::guideColor) m_cachedGuideColor = -1;
            if (key == keys::guideThickness) m_cachedGuideThickness = -1;
            if (key == keys::visualGuides) m_cachedVisualGuides = -1;
            if (key == keys::adaptiveTransition) m_cachedAdaptiveTransition = -1;
            if (key == keys::hierarchyFadeRange) m_cachedHierarchyFadeRange = -1;
            if (key == keys::hierarchyFadeLength) m_cachedHierarchyFadeLength = -1;
            if (key == keys::adjacentBoundary) m_cachedAdjacentBoundary = -1;
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
            if (oldValue != newValue) {
                MO2_TRACE(QStringLiteral("SETTING changed key=%1 old=%2 new=%3")
                    .arg(key, oldValue.isValid() ? oldValue.toString() : QStringLiteral("<unset>"),
                        newValue.isValid() ? newValue.toString() : QStringLiteral("<unset>")));
            }
#endif
			settingChanged(key, oldValue, newValue);
        }
	});
}

boost::signals2::connection Settings::onPluginStateChanged(const std::function<Settings::pluginStateChanged_t>& func) {
	return pluginStateChanged.connect(func);
}

boost::signals2::connection Settings::onSettingChanged(const std::function<Settings::settingChanged_t>& func) {
	return settingChanged.connect(func);
}

bool Settings::pluginState() const { return m_organizer.isPluginEnabled(Plugin::NAME); }

// Capture configured values once MO2's UI is initialized, rather than reading
// settings before the host has finished loading them. No other plugins' settings
// or profile paths are logged. No setting reads or formatting in a Normal build.
void Settings::traceCurrentSettings() const {
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
    try {
        MO2_TRACE(QStringLiteral("SETTINGS startup begin plugin_enabled=%1").arg(pluginState() ? 1 : 0));
        for (const auto* settingKey : {keys::alwaysShowSize, keys::debugNaming,
            keys::detachmentOrdering, keys::separatorOwnership, keys::dragDropBehavior,
            keys::directSeparatorNesting,
            keys::subIndentation, keys::adaptiveTransition, keys::hierarchyFadeRange,
            keys::hierarchyFadeLength, keys::adjacentBoundary, keys::visualGuides,
            keys::guideColor, keys::guideThickness, keys::guideTransition,
            keys::mainFadeRange, keys::mainFadeLength, keys::mainIdentifier,
            keys::collapseHotkey, keys::focusHotkey, keys::nestHotkey, keys::detachHotkey,
            keys::redoHotkey, keys::undoHotkey
#if MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR
            , keys::dragColorTransition
#endif
        }) {
            const auto keyText = QString::fromLatin1(settingKey);
            const auto storedValue = m_organizer.pluginSetting(Plugin::NAME, keyText);
            MO2_TRACE(QStringLiteral("SETTING startup key=%1 value=%2").arg(keyText,
                storedValue.isValid() ? storedValue.toString() : QStringLiteral("<unset>")));
        }
        MO2_TRACE(QStringLiteral("SETTING effective ownership=%1").arg(automaticAdoption() ?
            QStringLiteral("Automatic adoption") : QStringLiteral("Preserve ownership")));
        MO2_TRACE(QStringLiteral("SETTING effective extended_drag_color=%1 main_fade=%2")
            .arg(extendedDragColor() ? 1 : 0).arg(mainFade() ? 1 : 0));
        MO2_TRACE(QStringLiteral("SETTINGS startup end"));
    } catch (...) { /* A diagnostic settings read must not affect startup. */ }
#endif
}

QList<MOBase::PluginSetting> Settings::pluginSetting() {
    // Numbered keys keep the general options above the four hotkeys.
    return {
        {keys::alwaysShowSize, QObject::tr("Always show the number of mods in a separator."), false},
        {keys::debugNaming, QObject::tr("Use technical context-menu action names."), false},
        {keys::detachmentOrdering, QObject::tr("Detachment Ordering: 0 Original Priority, 1 Detachment Sequence."), 1},
        {keys::separatorOwnership, QObject::tr("Separator group behavior: 0 Preserve membership, 1 Automatic adoption for eligible complete separator group moves."), 0},
        {keys::directSeparatorNesting, QObject::tr("Direct separator nesting: 0 Disabled, 1 Enabled. Only direct separator-on-header drops; ordinary mod drops, context menu and hotkeys are unaffected."), 0},
        {keys::dragDropBehavior, QObject::tr("Detachment placement: 0 Above sub-separators, 1 Below sub-separators."), 1},
        {keys::subIndentation, QObject::tr("Additional sub-separator indentation in pixels (0–24)."), 12},
#if MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR
        {keys::dragColorTransition, QObject::tr("Experimental drag color transition: 0 Current, 1 Extended."), 0},
#endif
        {keys::adaptiveTransition, QObject::tr("Experimental Adaptive Transition: 0 Disabled, 1 Enabled."), 1},
        {keys::hierarchyFadeRange, QObject::tr("Hierarchy Unlimited fade range (0-100 percent)."), 40},
        {keys::hierarchyFadeLength, QObject::tr("Hierarchy fade length: 1 = 25 px, 2 = 50 px, 3 = 75 px, 4 = 100 px, 5 = Unlimited, 6 = 150 px, 7 = 200 px, 8 = Off."), 5},
        {keys::adjacentBoundary, QObject::tr("Adjacent Sub-Separator Boundary (Combined guides): 0 None, 1 Short, 2 Medium, 3 Full, 4 Adaptive."), 4},
        {keys::visualGuides, QObject::tr("Sub-Separator Visual Guides: 0 None, 1 Boundary Lines, 2 Hierarchy Guides, 3 Combined."), 0},
        {keys::guideColor, QObject::tr("Guide Color: 0 Automatic, 1 White, 2 Black."), 0},
        {keys::guideThickness, QObject::tr("Guide Thickness: 1 = 1 px, 2 = 1.25 px, 3 = 1.5 px, 4 = 2 px."), 1},
        {keys::guideTransition, QObject::tr("Separator guide transition: 0 Original, 1 Angular bevel, 2 Smooth curve."), 2},
        {keys::mainFadeRange, QObject::tr("Main Unlimited fade range (0-100 percent)."), 40},
        {keys::mainFadeLength, QObject::tr("Main separator fade length: 1 = 25 px, 2 = 50 px, 3 = 75 px, 4 = 100 px, 5 = Unlimited, 6 = 150 px, 7 = 200 px, 8 = Off."), 5},
        {keys::mainIdentifier, QObject::tr("Main separator identifier: 0 Standard, 1 Double Chevron, 2 Horizontal Cap, 3 Combined."), 0},
        {keys::collapseHotkey, QObject::tr("Collapse all separators."), QString("G")},
        {keys::focusHotkey, QObject::tr("Collapse other separators."), QString("Shift+G")},
        {keys::nestHotkey, QObject::tr("Move under previous separator (Qt key sequence)."), QString("Ctrl+Alt+S")},
        {keys::detachHotkey, QObject::tr("Move out with mods (Qt key sequence)."), QString("Ctrl+Alt+D")},
        {keys::redoHotkey, QObject::tr("Redo last recorded action."), QString("Ctrl+R")},
        {keys::undoHotkey, QObject::tr("Undo last recorded action."), QString("Ctrl+Z")},
    };
}

int Settings::guideTransition() const {
    if (m_cachedGuideTransition < 0) {
        const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::guideTransition);
        m_cachedGuideTransition = value.isValid() ? std::clamp(value.toInt(), 0, 2) : 2;
    }
    return m_cachedGuideTransition;
}
int Settings::mainFadeRange() const {
    if (m_cachedMainFadeRange < 0) {
        const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::mainFadeRange);
        m_cachedMainFadeRange = value.isValid() ? std::clamp(value.toInt(), 0, 100) : 40;
    }
    return m_cachedMainFadeRange;
}
int Settings::mainFadeLength() const {
    if (m_cachedMainFadeLength < 0) {
        const int value = m_organizer.pluginSetting(Plugin::NAME, keys::mainFadeLength).toInt();
        m_cachedMainFadeLength = value >= 1 && value <= 8 ? value : 5;
    }
    switch (m_cachedMainFadeLength) {
        case 8: return -1;
        case 5: return 0;
        case 6: return 150;
        case 7: return 200;
        default: return m_cachedMainFadeLength * 25;
    }
}
bool Settings::extendedDragColor() const {
#if MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR
    return m_organizer.pluginSetting(Plugin::NAME, keys::dragColorTransition).toInt() == 1;
#else
    return false; // Current, regardless of any previously stored experimental value.
#endif
}
bool Settings::adaptiveTransition() const {
    if (m_cachedAdaptiveTransition < 0) m_cachedAdaptiveTransition = m_organizer.pluginSetting(Plugin::NAME, keys::adaptiveTransition).toInt() == 1 ? 1 : 0;
    return m_cachedAdaptiveTransition == 1;
}
int Settings::hierarchyFadeRange() const {
    if (m_cachedHierarchyFadeRange < 0) {
        const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::hierarchyFadeRange);
        m_cachedHierarchyFadeRange = value.isValid() ? std::clamp(value.toInt(), 0, 100) : 40;
    }
    return m_cachedHierarchyFadeRange;
}
int Settings::hierarchyFadeLength() const {
    if (m_cachedHierarchyFadeLength < 0) {
        const int value = m_organizer.pluginSetting(Plugin::NAME, keys::hierarchyFadeLength).toInt();
        m_cachedHierarchyFadeLength = value >= 1 && value <= 8 ? value : 5;
    }
    switch (m_cachedHierarchyFadeLength) {
        case 8: return -1;
        case 5: return 0;
        case 6: return 150;
        case 7: return 200;
        default: return m_cachedHierarchyFadeLength * 25;
    }
}
int Settings::mainIdentifier() const {
    if (m_cachedMainIdentifier < 0) m_cachedMainIdentifier = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::mainIdentifier).toInt(), 0, 3);
    return m_cachedMainIdentifier;
}
bool Settings::mainFade() const { return true; }
QString Settings::collapseHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::collapseHotkey).toString(); }
QString Settings::focusHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::focusHotkey).toString(); }
QString Settings::nestHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::nestHotkey).toString(); }
QString Settings::detachHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::detachHotkey).toString(); }
QString Settings::undoHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::undoHotkey).toString(); }
QString Settings::redoHotkey() const { return m_organizer.pluginSetting(Plugin::NAME, keys::redoHotkey).toString(); }

bool Settings::debugNaming() const { return m_organizer.pluginSetting(Plugin::NAME, keys::debugNaming).toBool(); }

bool Settings::alwaysShowSize() const {
	return m_organizer.pluginSetting(Plugin::NAME, keys::alwaysShowSize).toBool();
}
int Settings::adjacentBoundary() const {
    if (m_cachedAdjacentBoundary < 0)
        m_cachedAdjacentBoundary = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::adjacentBoundary).toInt(), 0, 4);
    return m_cachedAdjacentBoundary;
}

int Settings::visualGuides() const { if (m_cachedVisualGuides < 0) m_cachedVisualGuides = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::visualGuides).toInt(), 0, 3); return m_cachedVisualGuides; }
int Settings::guideColor() const { if (m_cachedGuideColor < 0) m_cachedGuideColor = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::guideColor).toInt(), 0, 2); return m_cachedGuideColor; }
double Settings::guideThickness() const {
    constexpr double widths[] = {1.0, 1.25, 1.5, 2.0};
    if (m_cachedGuideThickness < 0) m_cachedGuideThickness = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::guideThickness).toInt(), 1, 4);
    return widths[m_cachedGuideThickness - 1];
}
int Settings::subIndentation() const {
    if (m_cachedSubIndentation < 0) m_cachedSubIndentation = std::clamp(m_organizer.pluginSetting(Plugin::NAME, keys::subIndentation).toInt(), 0, 24);
    return m_cachedSubIndentation;
}
int Settings::dragDropBehavior() const {
	return m_organizer.pluginSetting(Plugin::NAME, keys::dragDropBehavior).toInt() == 1 ? 1 : 0;
}

bool Settings::automaticAdoption() const {
    const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::separatorOwnership);
    return value.isValid() && value.toInt() == 1;
}

bool Settings::directSeparatorNesting() const {
    const auto value = m_organizer.pluginSetting(Plugin::NAME, keys::directSeparatorNesting);
    return value.isValid() && value.toInt() == 1;
}

int Settings::detachmentOrdering() const {
    return m_organizer.pluginSetting(Plugin::NAME, keys::detachmentOrdering).toInt() == 1 ? 1 : 0;
}

static Settings* s_instance;

Settings& Settings::init(MOBase::IOrganizer& organizer) {
	if (!s_instance) {
		s_instance = new Settings(organizer);
	} else if (&s_instance->m_organizer != &organizer) {
		delete s_instance;
		s_instance = new Settings(organizer);
	}
	return *s_instance;
}

Settings& Settings::instance() {
	assert(s_instance);
	return *s_instance;
}

} // namespace SubSeparator
