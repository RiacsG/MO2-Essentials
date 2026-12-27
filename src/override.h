#pragma once

#include <set>

#include <QAbstractProxyModel>
#include <QMenu>
#include <QSharedPointer>
#include <QStyledItemDelegate>
#include <QTreeView>

#include <mo.h>

class OrganizerCore;
class Profile;
class ModListView;
class ModInfo;

namespace SubSeparator::Override {

// Replace only the native Version-column delegate while Essentials is active.
QAbstractItemDelegate* createVersionDelegate(::ModListView* view, QAbstractItemDelegate* native);

class ModListView : public ::ModListView {
public:
	ModListView() = delete;

	void refreshExpandedItems();
	void refreshMarkersAndPlugins();
	QColor markerColor(const QModelIndex& index) const;
	std::vector<ModInfo::EFlag> modFlags(const QModelIndex& index, bool* forceCompact = nullptr) const;
	std::vector<ModInfo::EConflictFlag> conflictFlags(const QModelIndex& index, bool* forceCompact = nullptr) const;
	std::set<int32_t> contents(const QModelIndex& index, bool* includeChildren) const;
	QRect visualRect_(const QModelIndex& index) const; // virtual
	void drawBranches_(QPainter* painter, const QRect& rect,
		const QModelIndex& index) const; // virtual
	void mouseEvent(QMouseEvent* event); // mousePressEvent & mouseReleaseEvent
	void onExternalFolderDropped(const QUrl& url, int priority);
};

class ModListByPriorityProxy : public ::ModListByPriorityProxy {
public:
	ModListByPriorityProxy() = delete;

	bool canDropMimeData_(
		const QMimeData* data, Qt::DropAction action, int row, int column, const QModelIndex& parent) const; // virtual
	bool dropMimeData_(
		const QMimeData* data, Qt::DropAction action, int row, int column, const QModelIndex& parent); // virtual
	void buildTree();
};

class ModListViewActions : public ::ModListViewActions {
public:
	void installMod(const QString& archivePath = "", const QModelIndex& index = QModelIndex()) const;
	void createEmptyMod(const QModelIndex& index = QModelIndex()) const;
	void createSeparator(const QModelIndex& index = QModelIndex()) const;
	int findInstallPriority(const QModelIndex& index) const;
};

class ModListStyledItemDelegate : public QStyledItemDelegate {
public:
	ModListStyledItemDelegate() = delete;

	void paint_(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const;

private:
	ModListView* m_view;
};
static_assert(sizeof(ModListStyledItemDelegate) == 0x18);

} // namespace SubSeparator::Override
