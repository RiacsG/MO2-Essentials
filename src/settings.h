#pragma once

// Development-only drag color experiment. Keep off for public release.
#define MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR 0

#include <functional>

#include <boost/signals2.hpp>

#include <QSharedPointer>

#include <pluginsetting.h>

class ModInfo;

namespace MOBase {
class IOrganizer;
}

namespace SubSeparator {

void migrateExistingProfiles();
QString pathForProfile(const QString& name);
int getNestForProfile(const QSharedPointer<ModInfo>& mod, const QString& path);
int getMaxSizeForProfile(const QSharedPointer<ModInfo>& mod, const QString& path);

int getNest(const QSharedPointer<ModInfo>& mod);

void setNest(const QSharedPointer<ModInfo>& mod, int nest);

int getMaxSize(const QSharedPointer<ModInfo>& mod);

void setMaxSize(const QSharedPointer<ModInfo>& mod, int maxSize);

class Settings final {
public:
	using pluginStateChanged_t = void(bool newState);
	using settingChanged_t = void(const QString& key, const QVariant& oldValue, const QVariant& newVlaue);

	class keys {
	public:
        static constexpr auto dragColorTransition = "05_dragColorTransition";
        static constexpr auto adaptiveTransition = "05_adaptiveTransition";
        static constexpr auto hierarchyFadeRange = "05_hierarchyFadeRange";
        static constexpr auto hierarchyFadeLength = "05_hierarchyFadeLength";
        static constexpr auto adjacentBoundary = "05_adjacentSubSeparatorBoundary";
        static constexpr auto visualGuides = "05_visualGuides";
        static constexpr auto guideColor = "05_visualGuidesColor";
        static constexpr auto guideTransition = "05_separatorGuideTransition";
        static constexpr auto mainFadeRange = "05_mainFadeRange";
        static constexpr auto mainFadeLength = "05_mainSeparatorFadeLength";
        static constexpr auto mainIdentifier = "05_mainSeparatorIdentifier";
        static constexpr auto mainFade = "05_mainSeparatorFade";
        static constexpr auto collapseHotkey = "10_collapseHotkey";
        static constexpr auto focusHotkey = "11_focusHotkey";
        static constexpr auto guideThickness = "05_visualGuidesThickness";
		static constexpr auto nestHotkey = "06_nestHotkey";
		static constexpr auto detachHotkey = "07_detachHotkey";
		static constexpr auto undoHotkey = "09_undoHotkey";
		static constexpr auto redoHotkey = "08_redoHotkey";
		static constexpr auto debugNaming = "02_debugNaming";
		static constexpr auto alwaysShowSize = "01_alwaysShowSize";
		static constexpr auto subIndentation = "05_subSeparatorIndentation";
		static constexpr auto detachmentOrdering = "05_detachmentOrdering";
        static constexpr auto separatorOwnership = "05_separatorOwnership";
        static constexpr auto directSeparatorNesting = "05_directSeparatorNesting";
		static constexpr auto dragDropBehavior = "05_dragDropBehavior";
	};

public:
	static Settings& init(MOBase::IOrganizer& organizer);
	static Settings& instance();
	static QList<MOBase::PluginSetting> pluginSetting();
    static bool migratePluginIdentity(MOBase::IOrganizer& organizer);

	boost::signals2::connection onPluginStateChanged(const std::function<pluginStateChanged_t>& func);
	boost::signals2::connection onSettingChanged(const std::function<settingChanged_t>& func);

	bool pluginState() const;
    void traceCurrentSettings() const;

	QString nestHotkey() const;
	QString detachHotkey() const;
	QString undoHotkey() const;
	QString redoHotkey() const;
	bool debugNaming() const;
	bool alwaysShowSize() const;
    int subIndentation() const;
	int visualGuides() const;
    int adjacentBoundary() const;
    bool adaptiveTransition() const;
    bool extendedDragColor() const;
    int hierarchyFadeLength() const;
    int hierarchyFadeRange() const;
    int guideColor() const;
    double guideThickness() const;
    bool mainFade() const;
    int guideTransition() const;
    int mainFadeLength() const;
    int mainFadeRange() const;
    int mainIdentifier() const;
    QString collapseHotkey() const;
    QString focusHotkey() const;
	int dragDropBehavior() const;
	int detachmentOrdering() const;
    bool automaticAdoption() const;
    bool directSeparatorNesting() const;

private:
	Settings(MOBase::IOrganizer& organizer);

	Settings(const Settings&) = delete;
	Settings& operator=(const Settings&) = delete;
	Settings(Settings&&) = delete;
	Settings& operator=(Settings&&) = delete;

	boost::signals2::signal<pluginStateChanged_t> pluginStateChanged;
	boost::signals2::signal<settingChanged_t> settingChanged;

private:
    mutable int m_cachedSubIndentation = -1;
    mutable int m_cachedMainFade = -1;
    mutable int m_cachedGuideTransition = -1;
    mutable int m_cachedMainFadeRange = -1;
    mutable int m_cachedMainFadeLength = -1;
    mutable int m_cachedMainIdentifier = -1;
    mutable int m_cachedGuideColor = -1;
    mutable int m_cachedGuideThickness = -1;
    mutable int m_cachedVisualGuides = -1;
    mutable int m_cachedAdaptiveTransition = -1;
    mutable int m_cachedHierarchyFadeRange = -1;
    mutable int m_cachedHierarchyFadeLength = -1;
    mutable int m_cachedAdjacentBoundary = -1;

public:
	MOBase::IOrganizer& m_organizer;
};

} // namespace SubSeparator
