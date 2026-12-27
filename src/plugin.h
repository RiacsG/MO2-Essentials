#pragma once

#include <iplugin.h>
#include <QPointer>
#include <QPersistentModelIndex>
#include <QPoint>
#include <optional>
#include <vector>
#include <cstdint>
#include <functional>
#include <utility>
#include <map>
#include <set>
#include "movementplan.h"

class ModListView;
class QAbstractItemModel;
class QItemSelectionModel;
class QDropEvent;
class QTimer;
class QMenu;
class QAbstractItemDelegate;

namespace SubSeparator {

class Settings;

class Plugin final : public QObject, public MOBase::IPlugin {
	Q_OBJECT
	Q_INTERFACES(MOBase::IPlugin)
	Q_PLUGIN_METADATA(IID "org.tannin.SubSeparator" FILE "plugin.json")

public:
	static void checkRestoredHierarchy();
    static int hierarchyNotice(bool announce);
    static void scheduleHierarchyCheck();
    static constexpr auto NAME = "MO2 - Essentials";
    // Stable storage namespace: never rename this with the visible plugin.
    static constexpr auto METADATA_NAMESPACE = "Sub-Separator";

	bool init(MOBase::IOrganizer* organizer) override;
	QString name() const override;
	QString author() const override;
	QString description() const override;
	MOBase::VersionInfo version() const override;
	QList<MOBase::PluginSetting> settings() const override;

	bool eventFilter(QObject*, QEvent*) override;

private slots:
    void onNativeRefreshStarted();
    void onNativeRefreshFinished();
    void onNativeModInstalled(const QString& name);
	void onModRemoved(const QModelIndex& index, int first, int last);

	void onDownloadDropped(int row, int priority);
	void onExternalDropped(const QUrl& url, int priority);

private:
    std::optional<QPoint> separatorDropPosition(const QDropEvent& event) const;
	bool nestSelectedUnderPrevious();
	bool detachSelectedGroup();
	std::vector<int> selectedModIndexes() const;
	int selectedDetachSeparator(std::vector<int>* headers = nullptr) const;
	int selectedNestSeparator(std::vector<int>* headers = nullptr, std::vector<int>* effectiveRows = nullptr) const;
    int selectedSeparatorAction(bool nesting, std::vector<int>* headers, std::vector<int>* effectiveRows = nullptr) const;
    bool nestSelectedBatch(const std::vector<int>& indexes, const std::vector<int>& effectiveRows);
	bool batchNormalMods(bool adding, bool execute);
	struct DetachOrder {
        std::vector<int> original, detached;
        int placement = -1;
        int ordering = 0;
        bool operator==(const DetachOrder&) const = default;
    };
    struct Snapshot {
        QString profilePath;
		std::vector<int> order;
		std::vector<std::pair<int,int>> depths;
        std::vector<std::pair<int,int>> sizes;
        std::map<int, DetachOrder> detachOrders;
        bool operator==(const Snapshot&) const = default;
	};
	Snapshot snapshot() const;
    Snapshot m_detachState;
    bool detachNormalMods(const std::vector<int>& indexes, bool execute);
	bool restore(const Snapshot& state, const std::vector<int>* adoptionMove = nullptr,
        const std::vector<MovementPlan::Move>* detachSequence = nullptr);
	bool undoAction();
	bool redoAction();
	bool recordAction(bool (Plugin::*operation)());
    // Value-only history for explicitly detached separators, single or batch.
    struct BatchDetachExpansion {
        std::vector<std::pair<int, bool>> before, after;
    };
	struct HistoryEntry {
        Snapshot before, after;
        std::optional<MovementPlan::SelectionTransition> adoption;
        std::vector<int> adoptionMove;
        std::vector<int> groupMove;
        std::optional<MovementPlan::SelectionTransition> partialRedoSelection;
        bool batchNest = false;
        std::optional<BatchDetachExpansion> batchDetachExpansion;
        std::vector<int> batchDetachMove;
        std::vector<MovementPlan::Move> batchDetachSequence;
        bool reconciled = false;
    };
    using HistoryIdentities = std::map<int, std::pair<QString, MovementPlan::Kind>>;
    HistoryIdentities m_historyIdentities;
    std::optional<HistoryIdentities> historyIdentities(const Snapshot& state) const;
    void clearMovementHistory();
    bool reconcileMovementHistory();
    bool restoreReconciledHistory(const Snapshot& target, const Snapshot& fallback);
    std::optional<MovementPlan::SelectionTransition> m_pendingAdoptionSelection;
    std::vector<int> m_pendingAdoptionMove;
    bool m_pendingBatchNest = false;
    std::optional<BatchDetachExpansion> m_pendingBatchDetachExpansion;
    std::vector<int> m_pendingBatchDetachMove;
    std::vector<MovementPlan::Move> m_pendingBatchDetachSequence;
    std::vector<int> m_pendingGroupMove;
    std::optional<MovementPlan::Layout> m_pendingMainSelectionLayout;
    // Transient view context; history holds only identity/state pairs.
    struct ExpansionState {
        QPointer<ModListView> view;
        QPointer<QAbstractItemModel> model;
        QPointer<QItemSelectionModel> selection;
        QString profilePath;
        std::uint64_t epoch = 0;
        std::vector<std::pair<int, bool>> headers;
    };
    std::optional<ExpansionState> m_pendingMainExpansion;
    std::vector<int> m_pendingPreserveSelection;
    std::optional<ExpansionState> m_pendingPartialMainExpansion;
    std::vector<int> m_pendingPartialExpansionMove;
    ExpansionState captureExpansionState(const std::vector<int>& headerIds) const;
    bool expansionContextMatches(const ExpansionState& state) const;
    void restoreExpansionState(const ExpansionState& state);
    std::optional<BatchDetachExpansion> rememberBatchDetachExpansion(
        const ExpansionState& before, const ExpansionState& after,
        const std::vector<int>& headers) const;
    void applyBatchDetachExpansion(ExpansionState& current,
        std::optional<BatchDetachExpansion>& remembered, bool redo) const;
    void queueExpansionRestore(ExpansionState state);
    void queueBatchNestView(ExpansionState state, std::vector<int> ids, Snapshot committed);
    void queuePreservedMainView(ExpansionState state, std::vector<int> ids, Snapshot committed);
    void reconcileHistorySelection(const HistoryEntry& entry, bool redo);
    void preserveHistorySelection(const std::vector<int>& ids, const Snapshot& state);
	std::vector<HistoryEntry> m_undo, m_redo;
	bool m_restoring = false;
    bool m_plannedRecoveryFailed = false;
    std::uint64_t m_selectionEpoch = 0;
    struct ShiftBranchGesture {
        QPersistentModelIndex index;
        QString profilePath;
        std::uint64_t epoch;
    };
    std::optional<ShiftBranchGesture> m_shiftBranchGesture;
    std::optional<MovementPlan::Layout> captureMovementLayout(bool verifyTree,
        QString* reason = nullptr, bool* treeMismatch = nullptr) const;
	static inline Plugin* s_instance = nullptr;
	void appendHistory(const Snapshot& before, const Snapshot& after);
	void installHook();
	void installUi();
	void takeOverConnections();
	void uninstall();
    void populateContextMenu(QMenu* contextMenu);
    int contextCreationTarget() const;
    void createContextSubSeparator(const QString& targetName, const QString& profilePath, bool below = false);
    enum class CreationFocusKind { Separator, EmptyMod, InstalledMod, NestedSeparator };
    static bool selectCreatedItem(ModListView& view, const QString& name, CreationFocusKind kind,
        const QString& parentName = {});


public:
	// parentModIndex, row
	static inline std::pair<int, int> s_dropPosition;
    static inline bool s_previewDrag = false;
    static inline std::set<int> s_previewOwners;
    static inline std::set<int> s_previewReceiving;
    static void setPreviewOwners(std::set<int> owners, std::set<int> receiving = {});
	static bool recordMovement(bool track, const std::function<bool()>& operation);
    static bool selectCreatedSeparator(ModListView& view, const QString& name);
    static bool selectCreatedMod(ModListView& view, const QString& name);
    static bool setSubSeparatorsEnabled(bool enabled);
    static std::optional<MovementPlan::Layout> plannedLayout();
    static void queueGroupMove(const std::vector<int>& group);
    static void queuePartialMainExpansion(const std::vector<int>& group, const std::vector<int>& moving);
    static void queueAdoptedSelection(const std::vector<int>& originalGroup,
        const MovementPlan::Layout& expected, bool mainGroup = false);
    static bool applyDeepMovement(const MovementPlan::Layout& before,
        const MovementPlan::Layout& expected, const std::vector<int>& moving);
    static bool applyPlannedMovement(const MovementPlan::Layout& before,
        const MovementPlan::Layout& expected, const std::function<bool()>& move,
        bool allowTransientShallowHierarchy = false);

private:
	Settings* m_settings = nullptr;
	ModListView* m_modListView = nullptr;
	std::vector<QMetaObject::Connection> m_connections{};
    QPointer<QObject> m_contextMenuObserver;
    QPointer<QObject> m_createdItemFocus;
    bool m_nativeRefreshTracked = false;
    QTimer* m_noticeTimer=nullptr;
    QString m_noticeProfile;
    int m_noticeState=-1;
    bool m_nativeRefreshPending = false;
    QPointer<QAbstractItemDelegate> m_nativeVersionDelegate;
    QPointer<QAbstractItemDelegate> m_recursiveVersionDelegate;
};

} // namespace SubSeparator

Q_DECLARE_INTERFACE(SubSeparator::Plugin, "com.tannin.ModOrganizer.Plugin/2.0")
