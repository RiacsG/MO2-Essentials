#pragma once

// Development-only drag color experiment. Keep off for public release.
#define MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR 0

#include <functional>

#include <boost/signals2.hpp>

#include <QSharedPointer>

#include <pluginsetting.h>
#include "movementplan.h"

class ModInfo;

namespace MOBase {
class IOrganizer;
}

namespace SubSeparator {

std::optional<MovementPlan::Layout> inspectRestoreOrder(const QString&,const std::vector<int>&);
void recordRestorePair(const QString&,const MovementPlan::Layout&,const MovementPlan::Layout&) noexcept;
std::optional<MovementPlan::Layout> matchingRestore(const QString&,const MovementPlan::Layout&);
bool writeRestoreFields(const QString&,const MovementPlan::Layout&,const MovementPlan::Layout&,bool);
void migrateExistingProfiles();
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
#define MO2_INTEGRITY_TIMING
void traceCommit(const QString&, const QString&, const QString&, int) noexcept;
void traceObservedParent(const QString&, const QString&, const QString&, int) noexcept;
void traceWatchFiles(const QString&) noexcept;
void traceIntegrityDisk(const QString& path, const QString& event, bool force = true) noexcept;
#endif
bool subSeparatorsEnabledForProfile(const QString& path);
// A checkpoint lives in the existing profile metadata file. The setting is
// profile-local, and both variants honor the suspended state on restart.
bool suspendSubSeparators(const QString& path, const MovementPlan::Layout& before);
struct SuspensionResume {
    MovementPlan::Layout expected;
    int restored = 0, flattened = 0, changedBlocks = 0;
};
std::optional<SuspensionResume> resumeSubSeparators(const QString& path, const MovementPlan::Layout& flat);
bool rollbackSuspension(const QString&, const MovementPlan::Layout&);
bool recoverSuspendedState(const QString& path);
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
		static constexpr auto alwaysShowSize = "01_alwaysShowSize";
		static constexpr auto subIndentation = "05_subSeparatorIndentation";
		static constexpr auto detachmentOrdering = "05_detachmentOrdering";
        static constexpr auto separatorOwnership = "05_separatorOwnership";
        static constexpr auto directSeparatorNesting = "05_directSeparatorNesting";
        static constexpr auto maximumNestingDepth = "05_maximumNestingDepth";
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
    bool subSeparatorsEnabled() const;
    int maximumNestingDepth() const;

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
