#include "override.h"

#include <memory>
#include <ranges>
#include <stack>

#include <boost/container/flat_set.hpp>

#include <QApplication>
#include <QInputDialog>
#include <QPainter>
#include <QPainterPath>
#include <QHeaderView>
#include <QLinearGradient>
#include <algorithm>
#include <cmath>
#include <tuple>

#include <mo.h>

#include <filesystemutilities.h>
#include <report.h>

#include "plugin.h"
#include "settings.h"
#include "debugtrace.h"
#include "utils.h"

void walkDescendantIndex(
	const QAbstractItemModel& model, const std::function<void(const QModelIndex&)>& func, const QModelIndex& index) {
	std::stack<QModelIndex, std::vector<QModelIndex>> stack;
	stack.push(index);
	while (true) {
		auto& current = stack.top();
		if (!current.isValid()) {
			stack.pop();
			if (stack.empty())
				break;
			current = stack.top();
		} else if (model.hasChildren(current)) {
			func(current);
			stack.push(model.index(0, current.column(), current));
			continue;
		} else {
			func(current);
		}
		auto i = std::move(current);
		stack.pop();
		stack.push(i.siblingAtRow(i.row() + 1));
	};
}
void walkDescendantIndex(const QAbstractItemModel& model, const std::function<void(const QModelIndex&)>& func) {
	auto currentIndex = model.index(0, 0);
	walkDescendantIndex(model, func, currentIndex);
}
void walkDescendantIndex(const QModelIndex& parent, const std::function<void(const QModelIndex&)>& func) {
	auto model = parent.model();
	if (!parent.isValid() && !model && !model->hasChildren(parent))
		return;
	auto currentIndex = model->index(0, parent.column(), parent);
	walkDescendantIndex(*model, func, currentIndex);
}

namespace SubSeparator::Override {

void ModListView::refreshExpandedItems() {
	auto* model = m_sortProxy->sourceModel();
	auto& collapsed = m_collapsed[model];
	walkDescendantIndex(*model, [&](auto index) {
		if (!collapsed.contains(index.data(Qt::DisplayRole).toString())) {
			setExpanded(m_sortProxy->mapFromSource(index), true);
		}
	});
}

void ModListView::refreshMarkersAndPlugins() {
	QModelIndexList indexes = selectionModel()->selectedRows();
	std::set<QModelIndex> indexesSet{indexes.begin(), indexes.end()};
	if (m_core->settings().interface().collapsibleSeparatorsHighlightFrom()) {
		for (auto& idx : indexesSet) {
			if (hasCollapsibleSeparators() && model()->hasChildren(idx) && !isExpanded(idx)) {
				walkDescendantIndex(idx, [&indexesSet](auto dIndex) { indexesSet.insert(dIndex); });
			}
		}
	}
	indexes = {indexesSet.begin(), indexesSet.end()};
	setOverwriteMarkers(indexes);
	std::vector<unsigned int> modIndices{};
	for (auto& idx : indexes) {
		modIndices.push_back(idx.data(ModList::IndexRole).toInt());
	}
	m_core->pluginList()->highlightPlugins(modIndices, *m_core->directoryStructure());
	ui.pluginList->verticalScrollBar()->repaint();
}

QColor ModListView::markerColor(const QModelIndex& index) const {
	if (!index.isValid())
		return {};
	auto modIndex = index.data(ModList::IndexRole).toInt();
	bool highlight = m_markers.highlight.find(modIndex) != m_markers.highlight.end();
	bool overwrite = m_markers.overwrite.find(modIndex) != m_markers.overwrite.end();
	bool archiveOverwrite = m_markers.archiveOverwrite.find(modIndex) != m_markers.archiveOverwrite.end();
	bool archiveLooseOverwrite =
		m_markers.archiveLooseOverwrite.find(modIndex) != m_markers.archiveLooseOverwrite.end();
	bool overwritten = m_markers.overwritten.find(modIndex) != m_markers.overwritten.end();
	bool archiveOverwritten = m_markers.archiveOverwritten.find(modIndex) != m_markers.archiveOverwritten.end();
	bool archiveLooseOverwritten =
		m_markers.archiveLooseOverwritten.find(modIndex) != m_markers.archiveLooseOverwritten.end();

	if (highlight) {
		return ::Settings::instance().colors().modlistContainsPlugin();
	} else if (overwritten || archiveLooseOverwritten) {
		return ::Settings::instance().colors().modlistOverwritingLoose();
	} else if (overwrite || archiveLooseOverwrite) {
		return ::Settings::instance().colors().modlistOverwrittenLoose();
	} else if (archiveOverwritten) {
		return ::Settings::instance().colors().modlistOverwritingArchive();
	} else if (archiveOverwrite) {
		return ::Settings::instance().colors().modlistOverwrittenArchive();
	}

	if (auto rowIndex = index.sibling(index.row(), 0);
		hasCollapsibleSeparators() && m_core->settings().interface().collapsibleSeparatorsHighlightTo() &&
		model()->hasChildren(rowIndex) && !isExpanded(rowIndex)) {

		std::vector<QColor> colors;
		walkDescendantIndex(rowIndex, [this, &index, &colors](auto dIndex) {
			auto modInfo = ModInfo::getByIndex(dIndex.data(ModList::IndexRole).toInt());
			if (modInfo->isSeparator())
				return;
			auto dColor = markerColor(dIndex.sibling(dIndex.row(), index.column()));
			if (dColor.isValid())
				colors.push_back(dColor);
		});

		if (colors.empty()) {
			return QColor();
		}

		int r = 0, g = 0, b = 0, a = 0;
		for (auto& color : colors) {
			r += color.red();
			g += color.green();
			b += color.blue();
			a += color.alpha();
		}

		return QColor(r / (unsigned int)colors.size(), g / (unsigned int)colors.size(),
			b / (unsigned int)colors.size(), a / (unsigned int)colors.size());
	}

	return QColor();
}

std::vector<ModInfo::EFlag> ModListView::modFlags(const QModelIndex& index, bool* forceCompact) const {
	if (!index.isValid())
		return {};
	auto info = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
	auto flags = info->getFlags();
	bool compact = false;

	if (info->isSeparator() && hasCollapsibleSeparators() &&
		m_core->settings().interface().collapsibleSeparatorsIcons(ModList::COL_FLAGS) &&
		!isExpanded(index.sibling(index.row(), 0))) {
		std::set<ModInfo::EFlag> eFlags{flags.begin(), flags.end()};
		walkDescendantIndex(index, [&eFlags](auto index) {
			auto dFlags = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt())->getFlags();
			eFlags.insert(dFlags.begin(), dFlags.end());
		});
		flags = {eFlags.begin(), eFlags.end()};
		compact = true;
	}

	if (forceCompact)
		*forceCompact = compact;

	return flags;
}

std::vector<ModInfo::EConflictFlag> ModListView::conflictFlags(const QModelIndex& index, bool* forceCompact) const {
	if (!index.isValid())
		return {};
	auto info = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
	auto flags = info->getConflictFlags();
	bool compact = false;

	if (info->isSeparator() && hasCollapsibleSeparators() &&
		m_core->settings().interface().collapsibleSeparatorsIcons(ModList::COL_FLAGS) &&
		!isExpanded(index.sibling(index.row(), 0))) {
		std::set<ModInfo::EConflictFlag> eFlags{flags.begin(), flags.end()};
		walkDescendantIndex(index, [&eFlags](auto index) {
			auto dFlags = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt())->getConflictFlags();
			eFlags.insert(dFlags.begin(), dFlags.end());
		});
		flags = {eFlags.begin(), eFlags.end()};
		compact = true;
	}

	if (forceCompact)
		*forceCompact = compact;

	return flags;
}

std::set<int32_t> ModListView::contents(const QModelIndex& index, bool* includeChildren) const {
	if (!index.isValid())
		return {};
	auto info = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
	auto contents = info->getContents();
	bool children = false;

	if (info->isSeparator() && hasCollapsibleSeparators() &&
		m_core->settings().interface().collapsibleSeparatorsIcons(ModList::COL_CONTENT) &&
		!isExpanded(index.sibling(index.row(), 0))) {
		walkDescendantIndex(index, [&contents](auto index) {
			auto dContents = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt())->getContents();
			contents.insert(dContents.begin(), dContents.end());
		});
		children = true;
	}

	if (includeChildren)
		*includeChildren = children;

	return contents;
}

namespace {
// Apply the same offset to a nested separator and its owned rows. Native
// positive indentation keeps its original geometry and branch hit testing.
int nestedVisualOffset(const QModelIndex& index, int nativeIndent, const QRect& rect) {
    if (nativeIndent != 0 || !index.isValid() || !index.parent().isValid()) return 0;
    const int requested = Settings::instance().subIndentation();
    if (requested == 0) return 0;
    const auto mod = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
    if (!mod || (!mod->isSeparator() && !index.parent().parent().isValid())) return 0;
    return std::min(requested, std::max(0, rect.width() - rect.height() - 16));
}
}

QRect ModListView::visualRect_(const QModelIndex& index) const {
	QRect rect = QTreeView::visualRect(index);
	if (index.isValid() && index.column() == 0) {
		if (indentation() == 0)
			rect.adjust(rect.height() + nestedVisualOffset(index, 0, rect), 0, 0, 0);
		else if (index.parent().isValid() &&
				 !ModInfo::getByIndex(index.data(ModList::IndexRole).toInt())->isSeparator())
			rect.adjust(-indentation(), 0, 0, 0);
	}
	return rect;
}

namespace {
qreal branchCenterX(qreal rightEdge, int branchWidth) {
    return rightEdge - branchWidth / 2.0;
}
void paintAngularBranch(QPainter* painter, QPointF center, int side, bool expanded, const QColor& ink, int identifier) {
    if (side < 6) return;
    const qreal half = std::min(4.0, side * 0.25);
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->setPen(QPen(ink, 1.5, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    QPainterPath arrowPath;
    if (expanded) {
        arrowPath.moveTo(center.x() - half, center.y() - half / 2);
        arrowPath.lineTo(center.x(), center.y() + half / 2);
        arrowPath.lineTo(center.x() + half, center.y() - half / 2);
    } else {
        arrowPath.moveTo(center.x() - half / 2, center.y() - half);
        arrowPath.lineTo(center.x() + half / 2, center.y());
        arrowPath.lineTo(center.x() - half / 2, center.y() + half);
    }
    if ((identifier & 1) && side >= 10) {
        const qreal offset = std::min(2.0, side * 0.12);
        painter->drawPath(arrowPath.translated(expanded ? 0.0 : -offset, expanded ? -offset : 0.0));
        painter->drawPath(arrowPath.translated(expanded ? 0.0 : offset, expanded ? offset : 0.0));
    } else {
        painter->drawPath(arrowPath);
    }
    painter->restore();
}
// Independent drag-only opacity adjustment. No persisted settings or geometry changes.
// Single compile-time switch; keep the disabled diagnostic static out of MSVC's translation unit.
#define MO2_ESSENTIALS_DRAG_FEEDBACK_FADE_OVERRIDE 0
constexpr bool EnableDragFeedbackFadeOverride = MO2_ESSENTIALS_DRAG_FEEDBACK_FADE_OVERRIDE != 0;
qreal dragOpacityStrength(qreal available, int rangePercent) {
    if constexpr (EnableDragFeedbackFadeOverride) {
        if (rangePercent <= 25) return 0;
        const qreal rangeValue = std::clamp(qreal(rangePercent), qreal(0), qreal(100));
        const qreal reinforcement = rangeValue <= 50 ? (rangeValue-25)*0.004 :
            rangeValue <= 75 ? 0.10+(rangeValue-50)*0.002 : 0.15+(rangeValue-75)*0.004;
        return reinforcement*std::clamp((available-300.0)/600.0, qreal(0), qreal(1));
    } else {
        (void)available;
        (void)rangePercent;
        return 0;
    }
}
qreal reinforcedDragAlpha(qreal baseAlpha, qreal reinforcement) {
    if constexpr (EnableDragFeedbackFadeOverride) {
        if (reinforcement <= 0 || baseAlpha <= 0 || baseAlpha >= 1) return baseAlpha;
        return std::pow(baseAlpha, 1.0/(1.0+3.0*reinforcement));
    } else {
        (void)reinforcement;
        return baseAlpha;
    }
}
qreal feedbackStrength(qreal available, int rangePercent, int guideKind) {
    const qreal reinforcement = dragOpacityStrength(available, rangePercent);
#if defined(MO2_ESSENTIALS_DIAGNOSTIC) && MO2_ESSENTIALS_DRAG_FEEDBACK_FADE_OVERRIDE
    // Log each distinct guide/range/length bucket once, bounded per session.
    // The static and its destructor must not be compiled when the override is off.
    static std::set<std::tuple<int,int,int>> recorded;
    const auto signature = std::make_tuple(guideKind, rangePercent, static_cast<int>(std::round(available/25.0)));
    if (recorded.size() < 64 && recorded.insert(signature).second)
        MO2_TRACE(QStringLiteral("drag opacity guide=%1 range=%2 available_px=%3 strength=%4 alpha50=%5 alpha10=%6")
            .arg(guideKind).arg(rangePercent).arg(available,0,'f',1).arg(reinforcement,0,'f',4)
            .arg(reinforcedDragAlpha(0.5,reinforcement),0,'f',4).arg(reinforcedDragAlpha(0.1,reinforcement),0,'f',4));
#else
    (void)guideKind;
#endif
    return reinforcement;
}
// One viewport-coordinate fade shared by all rows of a nested main group.
struct HierarchyFade {
    qreal start = 0, end = 0;
    bool active = false;
    qreal reinforcement = 0;
    qreal alpha(qreal y) const {
        return active ? reinforcedDragAlpha(std::clamp((end-y)/(end-start), qreal(0), qreal(1)), reinforcement) : qreal(1);
    }
    QBrush brush(QColor ink, qreal x) const {
        if (!active) return QBrush(ink);
        QColor clear = ink; clear.setAlpha(0);
        QLinearGradient gradient(x,start,x,end);
        gradient.setColorAt(0,ink); gradient.setColorAt(1,clear);
        if (reinforcement > 0) {
            // Quadratically spaced opacity samples preserve detail near zero.
            for (int sampleIndex = 1; sampleIndex < 16; ++sampleIndex) {
                const qreal fraction = qreal(sampleIndex)/16.0;
                const qreal baseAlpha = fraction*fraction;
                QColor sampleInk = ink;
                sampleInk.setAlphaF(static_cast<float>(ink.alphaF()*reinforcedDragAlpha(baseAlpha, reinforcement)));
                gradient.setColorAt(1.0-baseAlpha, sampleInk);
            }
        }
        return QBrush(gradient);
    }
};
HierarchyFade hierarchyFadeFor(const QTreeView* view, const QModelIndex& main) {
    if (!main.isValid()) return {};
    const auto* model = main.model();
    auto endpoint = model->index(model->rowCount(main)-1, ModList::COL_NAME, main);
    if (endpoint.isValid() && view->isExpanded(endpoint) && model->hasChildren(endpoint))
        endpoint = model->index(model->rowCount(endpoint)-1, ModList::COL_NAME, endpoint);
    const QRect head = view->visualRect(main), endpointRect = view->visualRect(endpoint);
    if (!head.isValid() || !endpointRect.isValid()) return {};
    const qreal end = endpointRect.bottom()+1.0;
    const qreal available = end-head.bottom()-1.0;
    if (available <= 0) return {};
    const int maximum = Settings::instance().hierarchyFadeLength();
    if (maximum < 0) return {};
    const qreal length = maximum == 0 ? available * Settings::instance().hierarchyFadeRange() / 100.0 : std::min(available,qreal(maximum));
    if (length <= 0) return {};
    return {end-length,end,true,0};
}
bool dragFeedbackActive(int id) {
    if constexpr (EnableDragFeedbackFadeOverride) {
        return Plugin::s_previewDrag &&
            (Plugin::s_previewOwners.contains(id) || Plugin::s_previewReceiving.contains(id));
    } else {
        (void)id;
        return false;
    }
}
bool isDragFeedbackInk(const QColor& ink) {
    if constexpr (EnableDragFeedbackFadeOverride) {
        return Plugin::s_previewDrag &&
            (ink.rgb() == QColor(220,65,65).rgb() || ink.rgb() == QColor(121,198,139).rgb());
    } else {
        (void)ink;
        return false;
    }
}
HierarchyFade adjustedHierarchyFade(const HierarchyFade& normalFade, qreal available) {
    if constexpr (EnableDragFeedbackFadeOverride) {
        if (!Plugin::s_previewDrag || !normalFade.active ||
            Settings::instance().hierarchyFadeLength() != 0) return normalFade;
        auto adjusted = normalFade;
        adjusted.reinforcement = feedbackStrength(available, Settings::instance().hierarchyFadeRange(), 2);
        return adjusted;
    } else {
        (void)available;
        return normalFade;
    }
}
QColor normalGuideColor(int mode, const QPalette& palette) {
    // Cache the resolved color by its actual inputs; palette changes invalidate
    // naturally, including custom themes without a dedicated theme signal.
    static int previousMode = -1;
    static QRgb previousBase = 0;
    static QColor resolved;
    const QRgb base = palette.color(QPalette::Base).rgb();
    if (mode != previousMode || base != previousBase) {
        resolved = QColor(mode == 1 ? Qt::white : mode == 2 ? Qt::black :
                          qGray(base) < 128 ? Qt::white : Qt::black);
        previousMode = mode;
        previousBase = base;
    }
    return resolved;
}
}

void ModListView::drawBranches_(QPainter* painter, const QRect& rect, const QModelIndex& index) const {
    if (!index.isValid() || !model()->hasChildren(index) || indentation() <= 0 ||
        !hasCollapsibleSeparators()) {
        QTreeView::drawBranches(painter, rect, index);
        return;
    }
    const auto mod = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
    if (!mod || !mod->isSeparator()) {
        QTreeView::drawBranches(painter, rect, index);
        return;
    }
    const int branchWidth = indentation();
    paintAngularBranch(painter, QPointF(branchCenterX(rect.right() + 1.0, branchWidth),
        rect.top() + rect.height() / 2.0), std::min(branchWidth, rect.height()),
        isExpanded(index), palette().color(QPalette::Text),
        index.parent().isValid() ? 0 : Settings::instance().mainIdentifier());
}

bool handleBranchClick(ModListView* view, const QMouseEvent* event) {
	if (!view->hasCollapsibleSeparators() || view->indentation())
		return false;
	if (event->button() != Qt::MouseButton::LeftButton ||
		view->style()->styleHint(QStyle::SH_ListViewExpand_SelectMouseType, nullptr, view) != event->type())
		return false;
	auto pos = event->pos();
	auto index = view->indexAt(pos);
	if (!index.isValid() || index.column() != 0 || !view->model()->hasChildren(index))
		return false;
	auto rect = reinterpret_cast<QTreeView*>(view)->visualRect(index);
	if (!QRect(rect.x() - rect.height(), rect.y(), rect.height(), rect.height()).contains(pos))
		return false;
	auto modInfo = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
	if (!modInfo || !modInfo->isSeparator())
		return false;
	view->setExpanded(index, !view->isExpanded(index));
	return true;
}

void ModListView::mouseEvent(QMouseEvent* event) {
	if (handleBranchClick(this, event))
		return;

	auto triggers = editTriggers();
	if (event->modifiers() & Qt::AltModifier)
		setEditTriggers(NoEditTriggers);
	if (event->type() == QEvent::MouseButtonPress)
		QTreeView::mousePressEvent(event);
	else if (event->type() == QEvent::MouseButtonRelease)
		QTreeView::mouseReleaseEvent(event);
	setEditTriggers(triggers);
	const auto index = indexAt(event->pos());
	const auto* model = index.model();
	if (event->isAccepted() && hasCollapsibleSeparators() && index.isValid() && model->hasChildren(index)) {
		bool isAltModified = event->modifiers() & Qt::AltModifier;
		if (isAltModified && (event->modifiers() & Qt::ControlModifier)) {
            QItemSelection direct;
            for (int r = 0; r < model->rowCount(index); ++r) {
                const auto child = model->index(r, 0, index);
                const auto mod = ModInfo::getByIndex(child.data(ModList::IndexRole).toInt());
                if (mod && !mod->isSeparator()) direct.select(child, child);
            }
            selectionModel()->select(direct, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
            return;
        }

		if (isAltModified) {
			const auto flag =
				selectionModel()->isSelected(index) ? QItemSelectionModel::Select : QItemSelectionModel::Deselect;
			QItemSelection selection{};
			selection.merge({model->index(0, 0, index), model->index(model->rowCount(index) - 1, 0, index)},
				QItemSelectionModel::Select);
			walkDescendantIndex(index, [&model, &selection](auto index) {
				if (model->hasChildren(index))
					selection.merge({model->index(0, 0, index), model->index(model->rowCount(index) - 1, 0, index)},
						QItemSelectionModel::Select);
			});
			selectionModel()->select(selection, flag | QItemSelectionModel::Rows);
		}
	}
}

void ModListView::onExternalFolderDropped(const QUrl& url, int priority) {
	auto meta = metaObject();
	setWindowState(Qt::WindowActive);

	QFileInfo fileInfo(url.toLocalFile());

	MOBase::GuessedValue<QString> name;
	name.setFilter(&MOBase::fixDirectoryName);
	name.update(fileInfo.fileName(), MOBase::GUESS_PRESET);

	do {
		bool ok;
		name.update(QInputDialog::getText(this, meta->tr("Copy Folder...", nullptr),
						meta->tr("This will copy the content of %1 to a new mod.\n"
								 "Please enter the name:",
								nullptr)
							.arg(fileInfo.fileName()),
						QLineEdit::Normal, name, &ok),
			MOBase::GUESS_USER);
		if (!ok) {
			return;
		}
	} while (name->isEmpty());

	if (m_core->modList()->getMod(name) != nullptr) {
		MOBase::reportError(meta->tr("A mod with this name already exists.", nullptr));
		return;
	}

	if (hasCollapsibleSeparators() && sortOrder() == Qt::AscendingOrder) {
		Utils::lockAbovePosition(*m_byPriorityProxy, Plugin::s_dropPosition.first, Plugin::s_dropPosition.second);
	}

	auto* newMod = m_core->createMod(name);
	if (!newMod) {
		return;
	}

	if (0 <= Plugin::s_dropPosition.first) {
		if (auto parentModInfo = ModInfo::getByIndex(Plugin::s_dropPosition.first); parentModInfo->isSeparator()) {
			if (auto maxSize = getMaxSize(parentModInfo); 0 <= maxSize) {
				setMaxSize(parentModInfo, maxSize + 1);
			}
		}
	}

	if (!MOBase::copyDir(fileInfo.absoluteFilePath(), newMod->absolutePath(), true)) {
		return;
	}

	m_core->refresh();

	const auto index = ModInfo::getIndex(name);
	if (priority != -1) {
		m_core->modList()->changeModPriority(index, priority);
	}

	scrollToAndSelect(indexModelToView(m_core->modList()->index(index, 0)));
}

bool ModListByPriorityProxy::canDropMimeData_(
	const QMimeData* data, Qt::DropAction action, int row, int column, const QModelIndex& parent) const {
	const ModListDropInfo dropInfo(data, m_core);

	if (!dropInfo.isValid() || dropInfo.isLocalFileDrop()) {
		return QAbstractProxyModel::canDropMimeData(data, action, row, column, parent);
	}

	if (dropInfo.isModDrop()) {
		if (action)

			if (parent.isValid() && row == -1) {
				auto* parentItem = static_cast<TreeItem*>(parent.internalPointer());
				if (!parentItem->mod->isSeparator())
					return false;
				// A separator may only be nested directly under a top-level separator.
				// Do not silently turn a nested separator into a grandchild.
				if (getNest(parentItem->mod) != 0) {
					for (const auto sourceRow : dropInfo.rows()) {
						const auto dragged = ModInfo::getByIndex(sourceRow);
						if (dragged && dragged->isSeparator()) return false;
					}
				}
                for (const auto sourceRow : dropInfo.rows()) {
                    const auto dragged = ModInfo::getByIndex(sourceRow);
                    if (!dragged || !dragged->isSeparator()) continue;
                    const auto found = m_IndexToItem.find(sourceRow);
                    if (!Settings::instance().directSeparatorNesting() || found == m_IndexToItem.end() ||
                        std::any_of(found->second->children.begin(), found->second->children.end(),
                            [](const auto* child) { return child->mod->isSeparator(); })) {
                        Plugin::setPreviewOwners({});
                        return false;
                    }
                }
				for (const auto sourceRow : dropInfo.rows()) {
					const auto dragged = ModInfo::getByIndex(sourceRow);
                    if (dragged && dragged->isSeparator() && getNest(dragged) == 1) {
                        const auto& rows = dropInfo.rows();
                        const auto found = m_IndexToItem.find(sourceRow);
                        if (found == m_IndexToItem.end()) return false;
                        const auto* item = found->second.get();
                        if (item->parent != &m_Root && std::find(rows.begin(), rows.end(), item->parent->index) != rows.end()) return false;
                    }
                    if (parentItem->mod == dragged)
						return false;
				}
			} else {
				auto* parentItem = parent.isValid() ? static_cast<TreeItem*>(parent.internalPointer()) : &m_Root;
				if (!(0 <= row && row <= parentItem->children.size()))
					return false;
				if (m_sortOrder == Qt::AscendingOrder && parentItem == &m_Root && row == parentItem->children.size())
					return false;
				if (m_sortOrder == Qt::DescendingOrder && parentItem == &m_Root && row == 0)
					return false;
			}
	}

    const bool allowed = QAbstractProxyModel::canDropMimeData(data, action, row, column, parent);
    if (Plugin::s_previewDrag) {
        std::set<int> owners, receiving;
        if (allowed && action == Qt::MoveAction && dropInfo.isModDrop() && m_sortOrder == Qt::AscendingOrder) {
            auto* target = parent.isValid() ? static_cast<TreeItem*>(parent.internalPointer()) : &m_Root;
            if (row > 0 && row <= static_cast<int>(target->children.size()) &&
                target->children[row - 1]->mod->isSeparator() && m_dropExpanded &&
                m_dropPosition == ModListView::DropPosition::BelowItem)
                target = target->children[row - 1];
            const auto& rows = dropInfo.rows();
            for (auto id : rows) {
                const auto found = m_IndexToItem.find(id);
                if (found == m_IndexToItem.end()) continue;
                const auto* item = found->second.get();
                const auto* owner = item->parent;
                if (!item->mod->isSeparator() && owner && owner != &m_Root && owner != target &&
                    std::find(rows.begin(), rows.end(), owner->index) == rows.end())
                    owners.insert(static_cast<int>(owner->index));
                if (!item->mod->isSeparator() && owner != target && target != &m_Root &&
                    target->mod->isSeparator() && std::find(rows.begin(), rows.end(), target->index) == rows.end() &&
                    (!owner || owner == &m_Root || std::find(rows.begin(), rows.end(), owner->index) == rows.end()))
                    receiving.insert(static_cast<int>(target->index));
            }
        }
        Plugin::setPreviewOwners(std::move(owners), std::move(receiving));
    }
    return allowed;
}

bool ModListByPriorityProxy::dropMimeData_(
	const QMimeData* data, Qt::DropAction action, int row, int column, const QModelIndex& parent) {
	const ModListDropInfo dropInfo(data, m_core);
	MO2_TRACE_SCOPE("dropMimeData");
	MO2_TRACE(QStringLiteral("row=%1 column=%2 mod_drop=%3").arg(row).arg(column).arg(dropInfo.isModDrop() ? 1 : 0));
	const bool nestOnTarget = parent.isValid() && row == -1;
	// Reject unsupported second-level nesting even if dropMimeData is invoked
	// without the view first calling canDropMimeData.
	if (nestOnTarget && dropInfo.isModDrop()) {
        const auto& rows = dropInfo.rows();
        for (const auto index : rows) {
            const auto dragged = ModInfo::getByIndex(index);
            if (dragged && dragged->isSeparator()) {
                const auto found = m_IndexToItem.find(index);
                if (!Settings::instance().directSeparatorNesting() || found == m_IndexToItem.end() ||
                    std::any_of(found->second->children.begin(), found->second->children.end(),
                        [](const auto* child) { return child->mod->isSeparator(); })) {
                    MO2_TRACE(QStringLiteral("direct separator nesting blocked"));
                    Plugin::setPreviewOwners({});
                    return false;
                }
            }
            if (dragged && dragged->isSeparator() && getNest(dragged) == 1) {
                const auto* item = m_IndexToItem[index].get();
                if (item->parent != &m_Root && std::find(rows.begin(), rows.end(), item->parent->index) != rows.end()) return false;
            }
        }
		auto* target = static_cast<TreeItem*>(parent.internalPointer());
        if (!target || !target->mod || !target->mod->isSeparator()) return false;
		if (getNest(target->mod) != 0) {
			for (const auto sourceIndex : dropInfo.rows()) {
				const auto dragged = ModInfo::getByIndex(sourceIndex);
				if (dragged && dragged->isSeparator()) return false;
			}
		}
	}
	MO2_TRACE(dropInfo.isModDrop() ? QStringLiteral("drop IDs=%1").arg(Diagnostic::ids(dropInfo.rows())) : QStringLiteral("non-mod drop"));
    MO2_TRACE(QStringLiteral("drop ownership mode=%1").arg(Settings::instance().automaticAdoption() ?
        QStringLiteral("Automatic adoption") : QStringLiteral("Preserve ownership")));
	return Plugin::recordMovement(dropInfo.isModDrop(), [&]() -> bool {
	int sourceRow = -1;

	if (dropInfo.isLocalFileDrop()) {
		if (parent.isValid()) {
			sourceRow = static_cast<TreeItem*>(parent.internalPointer())->index;
		}
	} else {
		TreeItem* parentItem;
		int parentNest;
		if (parent.isValid()) {
			parentItem = static_cast<TreeItem*>(parent.internalPointer());
			parentNest = getNest(parentItem->mod);
		} else {
			parentItem = &m_Root;
			parentNest = -1;
		}

        if (m_sortOrder == Qt::AscendingOrder && nestOnTarget && dropInfo.isModDrop() &&
            parentItem != &m_Root && parentNest == 0 &&
            SubSeparator::Settings::instance().dragDropBehavior() == 0) {
            const auto& rows = dropInfo.rows();
            if (!rows.empty() && std::all_of(rows.begin(), rows.end(), [](auto id) {
                const auto mod = ModInfo::getByIndex(id);
                return mod && !mod->isSeparator();
            })) {
                const auto first = std::find_if(parentItem->children.begin(), parentItem->children.end(),
                    [](const auto* child) { return child->mod->isSeparator(); });
                if (first != parentItem->children.end()) {
                    row = static_cast<int>(std::distance(parentItem->children.begin(), first));
                    sourceRow = (*first)->index;
                }
            }
        }
		if (m_sortOrder == Qt::AscendingOrder) {
			if (sourceRow == -1 && 0 < row && parentItem->children[row - 1]->mod->isSeparator() && m_dropExpanded &&
				m_dropPosition == ModListView::DropPosition::BelowItem) {
				parentItem = parentItem->children[row - 1];
				parentNest = parentItem == &m_Root ? -1 : getNest(parentItem->mod);
				row = 0;
				if (!parentItem->children.empty())
					sourceRow = parentItem->children[0]->index;
			}
			if (sourceRow == -1) {
				if (row == -1 || parentItem->children.empty() || (int)parentItem->children.size() <= row) {
					row = -1;
					auto* item = parentItem;
					while (item->parent) {
						if (item->parent->children.size() != 0 && item->parent->children.back() != item) {
							sourceRow = item->parent->children[item->parent->childIndex(item) + 1]->index;
							break;
						}
						item = item->parent;
					}
					if (!item->parent) {
						sourceRow = ModInfo::getNumMods();
					}
				} else {
					sourceRow = parentItem->children[row]->index;
				}
			}

			boost::container::flat_set<int> dropIndexes{dropInfo.rows().begin(), dropInfo.rows().end()};
			if (dropIndexes.size() == 0 || dropIndexes.contains(parentItem->index)) {
				Plugin::s_dropPosition = {parentItem == &m_Root ? -1 : parentItem->index, row};
				MO2_TRACE(QStringLiteral("forward native drop sourceRow=%1").arg(sourceRow));
				return sourceModel()->dropMimeData(data, action, sourceRow, column, QModelIndex());
			}

			std::vector<int> dropRowsByPriority{dropIndexes.begin(), dropIndexes.end()};
			auto profile = m_core.currentProfile();
			std::sort(dropRowsByPriority.begin(), dropRowsByPriority.end(),
				[profile](auto a, auto b) { return profile->getModPriority(a) < profile->getModPriority(b); });
            // Automatic adoption is an explicit completed-drop policy, not a
            // global tree rule. Only one full nested group, within the same
            // main parent, can use it. Other drags retain the existing path.
            if (action == Qt::MoveAction && !nestOnTarget &&
                Settings::instance().automaticAdoption() && !dropRowsByPriority.empty()) {
                const auto found = m_IndexToItem.find(dropRowsByPriority.front());
                if (found != m_IndexToItem.end()) {
                    const auto* movingHeader = found->second.get();
                    auto* targetMain = parentItem;
                    while (targetMain != &m_Root && targetMain->parent != &m_Root)
                        targetMain = targetMain->parent;
                    if (movingHeader->mod && movingHeader->mod->isSeparator() &&
                        getNest(movingHeader->mod) == 1 && movingHeader->parent == targetMain &&
                        targetMain != &m_Root && targetMain->mod && getNest(targetMain->mod) == 0) {
                        std::vector<int> complete{static_cast<int>(movingHeader->index)};
                        for (const auto* child : movingHeader->children)
                            complete.push_back(static_cast<int>(child->index));
                        if (complete == dropRowsByPriority) {
                            const auto before = Plugin::plannedLayout();
                            if (!before) return false;
                            const auto expected = MovementPlan::adopt(*before, complete, sourceRow,
                                static_cast<int>(targetMain->index));
                            if (!expected) return false; // No-op or unsafe boundary; no metadata writes.
                            MO2_TRACE(QStringLiteral("automatic adoption header=%1 anchor=%2").arg(complete.front()).arg(sourceRow));
                            const bool committed = Plugin::applyPlannedMovement(*before, *expected, [&]() {
                                // Native mod drops return false even when they moved rows.
                                // The commit gate, not the return code, verifies success.
                                sourceModel()->dropMimeData(data, action, sourceRow, column, QModelIndex());
                                return true;
                            });
                            MO2_TRACE(QStringLiteral("automatic adoption verified=%1").arg(committed ? 1 : 0));
                            if (committed) Plugin::queueAdoptedSelection(complete, *expected);
                            // Preserve the native mod-drop return convention.
                            return false;
                        }
                    }
                }
            }
            if (action == Qt::MoveAction && !nestOnTarget && dropInfo.isModDrop() && !dropRowsByPriority.empty()) {
                const auto found = m_IndexToItem.find(dropRowsByPriority.front());
                if (found != m_IndexToItem.end() && found->second->mod->isSeparator()) {
                    const auto* header = found->second.get();
                    std::vector<int> complete{static_cast<int>(header->index)};
                    for (const auto* child : header->children) {
                        complete.push_back(static_cast<int>(child->index));
                        for (const auto* grandchild : child->children)
                            complete.push_back(static_cast<int>(grandchild->index));
                    }
                    if (complete == dropRowsByPriority) Plugin::queueGroupMove(complete);
                    else Plugin::queuePartialMainExpansion(complete, dropRowsByPriority);
                }
            }
			std::vector<int> separatorStack{};
			boost::container::flat_set<int> parents{};
			int rootSize = 0;
			std::map<int, int> maxSizeCounter{};
			for (auto dropRow : dropRowsByPriority) {
				auto item = m_IndexToItem[dropRow].get();
				if (int ret = [&]() -> int {
						parents.clear();
						for (auto i = item->parent; i != &m_Root; i = i->parent) {
							parents.insert(i->index);
						}
						for (; !separatorStack.empty(); separatorStack.pop_back()) {
							if (parents.contains(separatorStack.back()))
								return 1;
						}
						return 0;
					}();
					ret == 0) {
					rootSize++;
				} else {
					maxSizeCounter[separatorStack.back()]++;
				}
				if (item->mod->isSeparator()) {
					maxSizeCounter[item->index] = 0;
					separatorStack.push_back(item->index);
					// Only a direct drop ON a separator changes its nesting depth.
					// A drop between rows preserves the existing explicit hierarchy.
					if (item->parent != &m_Root && dropIndexes.contains(item->parent->index)) {
                        // A selected child travels with its selected parent.
                    } else if (nestOnTarget && parentItem != &m_Root) {
						setNest(item->mod, 1);
					} else {
						auto* oldParent = item->parent;
						while (oldParent != &m_Root && oldParent->parent != &m_Root)
							oldParent = oldParent->parent;
						auto* newParent = parentItem;
						while (newParent != &m_Root && newParent->parent != &m_Root)
							newParent = newParent->parent;
						if (oldParent != newParent) setNest(item->mod, 0);
					}
					for (auto i = item->parent; i != &m_Root; i = i->parent) {
						if (!dropIndexes.contains(i->index)) {
							if (auto maxSize = getMaxSize(i->mod); 0 <= maxSize) {
								setMaxSize(i->mod, std::max(0, maxSize - 1));
							}
							break;
						}
					}
				} else {
					for (auto i = item->parent; i != &m_Root; i = i->parent) {
						if (!dropIndexes.contains(i->index)) {
							if (auto maxSize = getMaxSize(i->mod); 0 <= maxSize) {
								setMaxSize(i->mod, std::max(0, maxSize - 1));
							}
							break;
						}
					}
				}
			}
			for (auto [index, maxSize] : maxSizeCounter) {
				setMaxSize(ModInfo::getByIndex(index), maxSize);
			}
			Utils::lockAbovePosition(*this, parentItem == &m_Root ? -1 : parentItem->index, row);
			if (parentItem != &m_Root) {
				if (auto maxSize = getMaxSize(parentItem->mod); 0 <= maxSize)
					setMaxSize(parentItem->mod, maxSize + rootSize);
			}
		} else {
			if (row == -1)
				sourceRow = m_Root.children[m_Root.childIndex(parentItem) - 1]->index;
			else if (row == 0 || (int)m_Root.children.size() <= row)
				sourceRow = ModInfo::getNumMods();
			else
				sourceRow = m_Root.children[row - 1]->index;
		}
	}

	MO2_TRACE(QStringLiteral("forward native drop sourceRow=%1").arg(sourceRow));
	return sourceModel()->dropMimeData(data, action, sourceRow, column, QModelIndex());
	});
}

void ModListByPriorityProxy::buildTree() {
	MO2_TRACE_SCOPE("buildTree");
	if (!sourceModel() || !m_profile)
		return;

	m_Root = {};

	for (auto& [index, item] : m_IndexToItem) {
		item->children.clear();
	}

	TreeItem* root = &m_Root;
	TreeItem* overwrite = nullptr;
	std::vector<TreeItem*> backups;

	const auto profilePath = pathForProfile(m_profile->name());
	auto& ibp = m_profile->getAllIndexesByPriority();
	if (m_sortOrder == Qt::AscendingOrder) {
		for (const auto& [priority, index] : ibp) {
			auto modInfo = ModInfo::getByIndex(index);
			TreeItem* item = m_IndexToItem[index].get();

			if (modInfo->isSeparator()) {
				int nest = std::min(1, getNestForProfile(modInfo, profilePath));
				if (nest && root == &m_Root) nest = 0;
				
				// A separator at depth N ends the previous separator at depth >= N.
				// Only nested separators have explicit ownership limits.
				while (root != &m_Root && (root->parent == &m_Root ? 0 : 1) >= nest)
					root = root->parent;
				item->parent = root;
				root->children.push_back(item);
				root = item;
			} else if (modInfo->isOverwrite()) {
				item->parent = &m_Root;
				overwrite = item;
			} else if (modInfo->isBackup()) {
				item->parent = &m_Root;
				backups.push_back(item);
			} else {
                if (root != &m_Root && root->parent != &m_Root) {
                    const int limit = getMaxSizeForProfile(root->mod, profilePath);
                    if (limit >= 0 && root->children.size() >= static_cast<size_t>(limit))
                        root = root->parent;
                }
				item->parent = root;
				root->children.push_back(item);
			}
		}
		m_Root.children.insert(
			m_Root.children.begin(), std::make_move_iterator(backups.begin()), std::make_move_iterator(backups.end()));
		if (overwrite != nullptr)
			m_Root.children.push_back(overwrite);
	} else {
		for (const auto& [priority, index] : ibp | std::views::reverse) {
			auto modInfo = ModInfo::getByIndex(index);
			TreeItem* item = m_IndexToItem[index].get();

			item->parent = &m_Root;
			if (modInfo->isOverwrite()) {
				overwrite = item;
			} else if (modInfo->isBackup()) {
				backups.push_back(item);
			} else {
				m_Root.children.push_back(item);
			}
		}
		m_Root.children.insert(m_Root.children.begin(), std::move(overwrite));
		m_Root.children.insert(
			m_Root.children.end(), std::make_move_iterator(backups.begin()), std::make_move_iterator(backups.end()));
	}
}

QString lockAbovePositionByIndex(::ModListView& view, const QModelIndex& index) {
	QString parentName{};
	if (view.hasCollapsibleSeparators() && view.sortOrder() == Qt::AscendingOrder) {
		if (index.isValid()) {
			auto priorityIndex = view.m_byPriorityProxy->mapFromSource(index);
			auto modIndex = priorityIndex.data(ModList::IndexRole).toInt();
			auto modInfo = ModInfo::getByIndex(modIndex);
			if (modInfo->isSeparator()) {
				Utils::lockAbovePosition(*view.m_byPriorityProxy, modIndex, -1);
				parentName = modInfo->name();
			} else if (auto parentIndex = priorityIndex.parent(); parentIndex.isValid()) {
				auto parentModIndex = parentIndex.data(ModList::IndexRole).toInt();
				Utils::lockAbovePosition(*view.m_byPriorityProxy, parentModIndex, priorityIndex.row());
				parentName = ModInfo::getByIndex(parentModIndex)->name();
			}
		} else {
			Utils::lockAbovePosition(*view.m_byPriorityProxy, -1, -1);
		}
	}
	return parentName;
}

void ModListViewActions::installMod(const QString& archivePath, const QModelIndex& index) const {
	auto meta = metaObject();
	try {
		QString path = archivePath;
		if (path.isEmpty()) {
			QStringList extensions = m_core.installationManager()->getSupportedExtensions();
			for (auto iter = extensions.begin(); iter != extensions.end(); ++iter) {
				*iter = "*." + *iter;
			}

			path = FileDialogMemory::getOpenFileName("installMod", m_parent, meta->tr("Choose Mod", nullptr),
				QString(), meta->tr("Mod Archive", nullptr).append(QString(" (%1)").arg(extensions.join(" "))));
		}

		if (path.isEmpty()) {
			return;
		} else {
			QString parentName{};
			if (m_view->hasCollapsibleSeparators() && m_view->sortOrder() == Qt::AscendingOrder)
				parentName = lockAbovePositionByIndex(*m_view, index);

			auto* modInterface = m_core.installMod(path, findInstallPriority(index), false, nullptr, QString());

			if (modInterface && !parentName.isEmpty()) {
				if (auto parentModInfo = ModInfo::getByName(parentName); parentModInfo->isSeparator()) {
					if (auto maxSize = getMaxSize(parentModInfo); 0 <= maxSize) {
						setMaxSize(parentModInfo, maxSize + 1);
						Utils::modListLayoutChanged(*m_view);
					}
				}
			}
		}
	} catch (const std::exception& e) {
		MOBase::reportError(e.what());
	}
}

void ModListViewActions::createEmptyMod(const QModelIndex& index) const {
	auto meta = metaObject();
	MOBase::GuessedValue<QString> name;
	name.setFilter(&MOBase::fixDirectoryName);

	while (name->isEmpty()) {
		bool ok;
		name.update(QInputDialog::getText(m_parent, meta->tr("Create Mod...", nullptr),
						meta->tr("This will create an empty mod.\n"
								 "Please enter a name:",
							nullptr),
						QLineEdit::Normal, "", &ok),
			MOBase::GUESS_USER);
		if (!ok) {
			return;
		}
	}

	if (m_core.modList()->getMod(name) != nullptr) {
		MOBase::reportError(meta->tr("A mod with this name already exists", nullptr));
		return;
	}

	QString parentName{};
	if (m_view->hasCollapsibleSeparators() && m_view->sortOrder() == Qt::AscendingOrder)
		parentName = lockAbovePositionByIndex(*m_view, index);

	const int newPriority = findInstallPriority(index);

	if (m_core.createMod(name) == nullptr) {
		return;
	}
	if (!parentName.isEmpty()) {
		if (auto parentModInfo = ModInfo::getByName(parentName); parentModInfo->isSeparator()) {
			if (auto maxSize = getMaxSize(parentModInfo); 0 <= maxSize) {
				setMaxSize(parentModInfo, maxSize + 1);
			}
		}
	}

	m_core.refresh();

	const auto mIndex = ModInfo::getIndex(name);
	if (newPriority >= 0) {
		m_core.modList()->changeModPriority(mIndex, newPriority);
	}

	m_view->scrollToAndSelect(m_view->indexModelToView(m_core.modList()->index(mIndex, 0)));
}

void ModListViewActions::createSeparator(const QModelIndex& index) const {
	auto meta = metaObject();
	MOBase::GuessedValue<QString> name;
	while (name->isEmpty()) {
		bool ok;
		name.update(QInputDialog::getText(m_parent, meta->tr("Create Mod...", nullptr),
						meta->tr("This will create an empty mod.\n"
								 "Please enter a name:",
							nullptr),
						QLineEdit::Normal, "", &ok),
			MOBase::GUESS_USER);
		if (!ok) {
			return;
		}
	}
	if (m_core.modList()->getMod(name) != nullptr) {
		MOBase::reportError(meta->tr("A separator with this name already exists", nullptr));
		return;
	}
	name->append("_separator");
	if (m_core.modList()->getMod(name) != nullptr) {
		return;
	}

	int newPriority = -1;
	int newNest = 0;
	int newMaxSize = -1;
	if (index.isValid() && m_view->sortColumn() == ModList::COL_PRIORITY) {
		auto modIndex = index.data(ModList::IndexRole).toInt();
		auto modInfo = ModInfo::getByIndex(modIndex);
		if (m_view->sortOrder() == Qt::AscendingOrder) {
			auto priorityIndex = m_view->m_byPriorityProxy->mapFromSource(index);
			if (modInfo->isSeparator()) {
				while (priorityIndex.isValid()) {
					if (auto siblingIndex = priorityIndex.siblingAtRow(priorityIndex.row() + 1);
						siblingIndex.isValid()) {
						newPriority =
							m_core.currentProfile()->getModPriority(siblingIndex.data(ModList::IndexRole).toInt());
						break;
					}
					priorityIndex = priorityIndex.parent();
				}
				newNest = 0; // New separators start independent; nest explicitly via drop or hotkey.
				if (auto maxSize = getMaxSize(modInfo); 0 <= maxSize) {
					setMaxSize(modInfo, maxSize + 1);
					newMaxSize = 0;
				}
			} else {
				newPriority = m_core.currentProfile()->getModPriority(modIndex);
				if (auto parentIndex = priorityIndex.parent(); parentIndex.isValid()) {
					auto parentModInfo = ModInfo::getByIndex(parentIndex.data(ModList::IndexRole).toInt());
					newNest = 0; // New separators start independent.
					newMaxSize = newNest == 0 ? -1 : parentIndex.model()->rowCount(parentIndex) - priorityIndex.row();
					if (auto maxSize = getMaxSize(parentModInfo); 0 < maxSize) {
						setMaxSize(parentModInfo, maxSize - newMaxSize);
					}
				}
			}
		} else {
			newPriority = m_core.currentProfile()->getModPriority(modIndex);
			newPriority++;
		}
	}

	if (m_core.createMod(name) == nullptr) {
		return;
	}

	m_core.refresh();

	const auto mIndex = ModInfo::getIndex(name);
	if (newPriority >= 0) {
		m_core.modList()->changeModPriority(mIndex, newPriority);
	}
	if (0 < newNest)
		setNest(ModInfo::getByIndex(mIndex), newNest);
	if (-1 < newMaxSize)
		setMaxSize(ModInfo::getByIndex(mIndex), newMaxSize);
	Utils::modListLayoutChanged(*m_view);

	if (auto c = m_core.settings().colors().previousSeparatorColor()) {
		ModInfo::getByIndex(mIndex)->setColor(*c);
	}

	m_view->scrollToAndSelect(m_view->indexModelToView(m_core.modList()->index(mIndex, 0)));
}

int ModListViewActions::findInstallPriority(const QModelIndex& index) const {
	int newPriority = -1;
	if (index.isValid() && m_view->sortColumn() == ModList::COL_PRIORITY) {
		auto modIndex = index.data(ModList::IndexRole).toInt();
		auto modInfo = ModInfo::getByIndex(modIndex);
		if (m_view->sortOrder() == Qt::AscendingOrder) {
			auto priorityIndex = m_view->m_byPriorityProxy->mapFromSource(index);
			if (modInfo->isSeparator()) {
				while (priorityIndex.isValid()) {
					if (auto siblingIndex = priorityIndex.siblingAtRow(priorityIndex.row() + 1);
						siblingIndex.isValid()) {
						newPriority =
							m_core.currentProfile()->getModPriority(siblingIndex.data(ModList::IndexRole).toInt());
						break;
					}
					priorityIndex = priorityIndex.parent();
				}
			} else {
				newPriority = m_core.currentProfile()->getModPriority(modIndex);
			}
		} else {
			newPriority = m_core.currentProfile()->getModPriority(modIndex);
			newPriority++;
		}
	}
	return newPriority;
}

void ModListStyledItemDelegate::paint_(
	QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const {
	if (!index.isValid()) {
		QStyledItemDelegate::paint(painter, option, index);
		return;
	}

	QStyleOptionViewItem opt(option);
	auto modInfo = ModInfo::getByIndex(index.data(ModList::IndexRole).toInt());
	auto indentSize = m_view->indentation();

	if (index.column() == 0) {
		if (indentSize == 0) {
			auto branchSize = option.rect.height();
			const int nestedOffset = nestedVisualOffset(index, indentSize, option.rect);
			opt.rect.adjust(branchSize + nestedOffset, 0, 0, 0);
			if (m_view->hasCollapsibleSeparators() && modInfo->isSeparator()) {
				QStyleOptionViewItem branch;
				branch.rect = QRect(option.rect.x() + nestedOffset, option.rect.y(), branchSize, branchSize);
				branch.state = option.state;
				const auto* widget = option.widget;
				QStyle* style = widget ? widget->style() : QApplication::style();
				if (index.model()->hasChildren(index)) {
                    paintAngularBranch(painter, QPointF(branchCenterX(branch.rect.right() + 1.0, branchSize),
                        branch.rect.top() + branchSize / 2.0), branchSize,
                        m_view->isExpanded(index), option.palette.color(QPalette::Text),
                        index.parent().isValid() ? 0 : Settings::instance().mainIdentifier());
                } else {
                    style->drawPrimitive(QStyle::PE_IndicatorBranch, &branch, painter, widget);
                }
			}
		} else {
			if (index.parent().isValid() && !modInfo->isSeparator())
				opt.rect.adjust(-indentSize, 0, 0, 0);
		}
	}

	auto color = m_view->markerColor(index);
	if (!color.isValid()) {
		color = index.data(Qt::BackgroundRole).value<QColor>();
	}
	opt.backgroundBrush = color;
	auto bg = opt.palette.base().color();
	if (opt.features & QStyleOptionViewItem::Alternate) {
		bg = opt.palette.alternateBase().color();
	}
	if (color.isValid()) {
		if (((index.column() == ModList::COL_NAME || index.column() == ModList::COL_PRIORITY) &&
				ModInfo::getByIndex(index.data(ModList::IndexRole).toInt())->isSeparator()) ||
			index.column() == ModList::COL_NOTES) {
			const auto a = color.alpha() / 255.;
			int r = (int)((1 - a) * bg.red() + a * color.red()), g = (int)((1 - a) * bg.green() + a * color.green()),
				b = (int)((1 - a) * bg.blue() + a * color.blue());
			opt.palette.setBrush(QPalette::Text, ColorSettings::idealTextColor(QColor(r, g, b)));
		}
	}

	QStyledItemDelegate::paint(painter, opt, index);
    if (index.column() == ModList::COL_NAME && m_view->hasCollapsibleSeparators() &&
        m_view->sortOrder() == Qt::AscendingOrder && m_view->sortColumn() == ModList::COL_PRIORITY &&
        (Settings::instance().visualGuides() & 2)  ) {
        const auto parent = index.parent();
        if (parent.isValid() && !parent.parent().isValid()) {
            const QRect parentRect = m_view->visualRect(parent);
            const qreal start = parentRect.bottom() + 1.0;
            // The hierarchy has at most one nested separator level. Resolve the
            // visible endpoint by direct indexing, without walking the subtree.
            const auto* treeModel = index.model();
            auto endpoint = treeModel->index(treeModel->rowCount(parent) - 1, ModList::COL_NAME, parent);
            if (endpoint.isValid() && m_view->isExpanded(endpoint) && treeModel->hasChildren(endpoint))
                endpoint = treeModel->index(treeModel->rowCount(endpoint) - 1, ModList::COL_NAME, endpoint);
            const QRect endRect = m_view->visualRect(endpoint);
            const qreal available = endRect.isValid() ? std::max(qreal(0), endRect.bottom() + 1.0 - start) : 0.0;
            int firstSub = -1, lastSub = -1;
            bool expandedSub = false;
            int lastExpandedSub = -1;
            for (int r = 0; r < treeModel->rowCount(parent); ++r) {
                const auto child = treeModel->index(r, ModList::COL_NAME, parent);
                const auto childMod = ModInfo::getByIndex(child.data(ModList::IndexRole).toInt());
                if (!childMod || !childMod->isSeparator()) continue;
                if (firstSub < 0) firstSub = r;
                lastSub = r;
                if (m_view->isExpanded(child) && treeModel->hasChildren(child)) {
                    expandedSub = true;
                    lastExpandedSub = r;
                }
            }
            const auto hierarchy = firstSub >= 0 ? hierarchyFadeFor(m_view,parent) : HierarchyFade{};

            const int maximum = firstSub >= 0 ? Settings::instance().hierarchyFadeLength()
                                               : Settings::instance().mainFadeLength();
            const bool solid = expandedSub;
            const bool trailing = lastSub >= 0 && index.row() > lastSub;
            const bool inHierarchy = firstSub >= 0 && index.row() >= firstSub && index.row() <= lastSub;
            const int transition = Settings::instance().guideTransition();
            const bool returnRow = trailing && index.row() == lastSub + 1;
            const auto lastIndex = lastSub >= 0 ? treeModel->index(lastSub, ModList::COL_NAME, parent) : QModelIndex{};
            const auto lastVisible = lastIndex.isValid() && m_view->isExpanded(lastIndex) && treeModel->hasChildren(lastIndex)
                ? treeModel->index(treeModel->rowCount(lastIndex)-1, ModList::COL_NAME, lastIndex) : lastIndex;
            const auto firstIndex = firstSub >= 0 ? treeModel->index(firstSub, ModList::COL_NAME, parent) : QModelIndex{};
            const QRect firstRect = m_view->visualRect(firstIndex);
            const qreal mainX = branchCenterX(parentRect.left(), indentSize == 0 ? parentRect.height() : indentSize);
            const qreal subX = firstRect.isValid() ? branchCenterX(firstRect.left(), indentSize == 0 ? firstRect.height() : indentSize) : mainX;
            const qreal y0 = option.rect.top(), y1 = option.rect.bottom() + 1.0;
            const qreal width = Settings::instance().guideThickness();
            const bool fading = maximum >= 0;
            const qreal faint = 0.25;
            const qreal entryEnd = firstRect.isValid() ? firstRect.bottom() + 1.0 : start;
            const qreal entryLength = std::max(qreal(1), entryEnd - start);
            const qreal approachLength = maximum <= 0 ? entryLength : std::min(entryLength, qreal(maximum));
            const qreal returnStart = trailing ? m_view->visualRect(lastVisible).bottom() + 1.0 : start;
            const bool canBend = transition != 0 && indentSize == 0 && std::abs(subX-mainX) > 0.0;
            const qreal returnRun = trailing && canBend ? std::min(std::abs(subX-mainX), qreal(option.rect.height())) : 0.0;
            const qreal fadeStart = trailing ? returnStart + returnRun : start;
            const qreal fadeAvailable = trailing ? std::max(qreal(0), endRect.bottom() + 1.0 - fadeStart) : available;
            const qreal fadeLength = maximum <= 0 ? fadeAvailable : std::min(fadeAvailable, qreal(maximum));
            const int mainId = parent.data(ModList::IndexRole).toInt();
            const QColor normal = normalGuideColor(Settings::instance().guideColor(), option.palette);
            const auto ownerInk = [&](int id) {
                return Plugin::s_previewOwners.contains(id) ? QColor(220,65,65) :
                    Plugin::s_previewReceiving.contains(id) ? QColor(121,198,139) : normal;
            };
            const QColor mainInk = ownerInk(mainId);
            // A row starts in the preceding owner's color and ends in its own.
            // The separator header is the transition span, independent of opacity.
            const auto rowInk = [&](int row) -> QColor {
                if (row < 0) return mainInk;
                const auto item = treeModel->index(row, ModList::COL_NAME, parent);
                if (!item.isValid()) return mainInk;
                const int id = item.data(ModList::IndexRole).toInt();
                const auto info = ModInfo::getByIndex(id);
                return info && info->isSeparator() ? ownerInk(id) : mainInk;
            };
            const QColor previousInk = rowInk(index.row()-1);
            const auto blendInk = [](const QColor& a, const QColor& b, qreal t) {
                t = std::clamp(t, qreal(0), qreal(1));
                return QColor::fromRgbF(a.redF()+(b.redF()-a.redF())*t,
                    a.greenF()+(b.greenF()-a.greenF())*t,
                    a.blueF()+(b.blueF()-a.blueF())*t, 1.0);
            };
            const auto opacity = [](QColor ink, qreal alpha) {
                ink.setAlphaF(static_cast<float>(std::clamp(alpha, qreal(0), qreal(1))));
                return ink;
            };
            const auto approachAlpha = [&](qreal y) {
                if (solid || !fading) return qreal(1);
                const qreal t = std::clamp((y-start)/approachLength, qreal(0), qreal(1));
                return qreal(0.7) + (faint-qreal(0.7))*t;
            };
            const auto stroke = [&](const QPainterPath& path, qreal top, qreal bottom, QColor from, QColor to) {
                if (bottom <= top) return;
                QLinearGradient gradient(mainX, top, mainX, bottom);
                if (firstSub >= 0 && maximum == 0 && Settings::instance().hierarchyFadeRange() == 0) {
                    from.setAlphaF(1.0f); to.setAlphaF(1.0f);
                }
                const auto feedbackHierarchy = (isDragFeedbackInk(from) || isDragFeedbackInk(to))
                    ? adjustedHierarchyFade(hierarchy, available) : hierarchy;
                if (hierarchy.active) {
                    from.setAlphaF(static_cast<float>((isDragFeedbackInk(from) ? feedbackHierarchy : hierarchy).alpha(top)));
                    to.setAlphaF(static_cast<float>((isDragFeedbackInk(to) ? feedbackHierarchy : hierarchy).alpha(bottom)));
                }
                gradient.setColorAt(0, from); gradient.setColorAt(1, to);
                const auto segmentFade = isDragFeedbackInk(from) && isDragFeedbackInk(to) ? feedbackHierarchy : hierarchy;
                if (segmentFade.active && segmentFade.start > top && segmentFade.start < bottom) {
                    const qreal t = (segmentFade.start-top)/(bottom-top);
                    QColor middle = QColor::fromRgbF(from.redF()+(to.redF()-from.redF())*t,
                        from.greenF()+(to.greenF()-from.greenF())*t,
                        from.blueF()+(to.blueF()-from.blueF())*t, 1.0);
                    gradient.setColorAt(t, middle);
                }
                painter->save();
                painter->setRenderHint(QPainter::Antialiasing, true);
                painter->setPen(QPen(QBrush(gradient), width, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
                painter->drawPath(path);
                painter->restore();
            };
            const auto vertical = [&](qreal x, qreal top, qreal bottom, QColor from, QColor to) {
                QPainterPath path; path.moveTo(x,top); path.lineTo(x,bottom);
                stroke(path,top,bottom,from,to);
            };
            const auto owner = ModInfo::getByIndex(mainId);
            if (owner && owner->isSeparator() && parentRect.isValid() && m_view->isExpanded(parent)) {
                const bool first = index.row() == firstSub;
                const bool terminal = index.row() == lastSub && lastSub == treeModel->rowCount(parent)-1 &&
                    !(m_view->isExpanded(index) && treeModel->hasChildren(index));
                // Fade the terminal collapsed run after the last expanded child.
                // Do not dim an intervening sibling or a hierarchy returning to main mods.
                const bool endRun = fading && solid && index.row() > lastExpandedSub &&
                    lastSub == treeModel->rowCount(parent)-1;
                const auto endAlpha = [&](qreal y) -> qreal {
                    if (!endRun) return solid || !fading ? qreal(1) : faint;
                    const auto runIndex = treeModel->index(lastExpandedSub+1, ModList::COL_NAME, parent);
                    const qreal runTop = m_view->visualRect(runIndex).top();
                    const QRect lastRect = m_view->visualRect(lastIndex);
                    const qreal lastMid = lastRect.top()+lastRect.height()/2.0;
                    const qreal lastGap = treeModel->hasChildren(lastIndex) ? std::min(qreal(5),lastRect.height()/2.0) : 0.0;
                    const qreal runEnd = std::min(lastRect.bottom()+1.0,lastMid+lastGap+std::max(qreal(2),(lastRect.bottom()+1.0-lastMid-lastGap)*0.65));
                    return 1.0-std::clamp((y-runTop)/std::max(qreal(1),runEnd-runTop),qreal(0),qreal(1));
                };
                if (inHierarchy && modInfo->isSeparator()) {
                    const QColor subInk = ownerInk(index.data(ModList::IndexRole).toInt());
                    const qreal alpha = solid || !fading ? 1.0 : faint;
                    const qreal mid = (y0+y1)/2.0;
                    // Only reserve space for a branch arrow that can actually be drawn.
                    const qreal gap = treeModel->hasChildren(index) ? std::min(qreal(5), (y1-y0)/2.0) : 0.0;
                    const auto headerInk = [&](qreal y) {
                        const qreal t = (y-y0)/(y1-y0);
                        return blendInk(previousInk, subInk, Settings::instance().extendedDragColor() ? std::clamp(t*1.25+0.10,qreal(0),qreal(1)) : t);
                    };
                    if (first && canBend) {
                        const qreal run = std::min(std::abs(subX-mainX), y1-y0);
                        const qreal bend = y1-run;
                        QPainterPath path; path.moveTo(mainX,y0); path.lineTo(mainX,bend);
                        if (transition == 2) path.cubicTo(mainX,bend+run*0.5,subX,bend+run*0.5,subX,y1);
                        else path.lineTo(subX,y1);
                        // Terminal collapsed children need no full-height tail.
                        if (terminal) {
                            const qreal stop = std::min(y1,mid+gap+std::max(qreal(2), (y1-mid-gap)*0.65));
                            painter->save();
                            painter->setClipRect(QRectF(std::min(mainX,subX)-width,y0,std::abs(subX-mainX)+2*width,stop-y0),Qt::IntersectClip);
                            stroke(path,y0,stop,opacity(mainInk,approachAlpha(y0)),opacity(subInk,0));
                            painter->restore();
                        } else stroke(path,y0,y1,opacity(mainInk,approachAlpha(y0)),opacity(subInk,alpha));
                    } else {
                        const qreal stop = terminal ? std::min(y1,mid+gap+std::max(qreal(2),(y1-mid-gap)*0.65)) : y1;
                        if (gap == 0.0 && (!terminal || endRun)) {
                            vertical(subX,y0,stop,opacity(headerInk(y0),endAlpha(y0)),opacity(headerInk(stop),terminal ? 0.0 : endAlpha(stop)));
                        } else {
                            vertical(subX,y0,mid-gap,opacity(headerInk(y0),endAlpha(y0)),opacity(headerInk(mid-gap),endAlpha(mid-gap)));
                            vertical(subX,mid+gap,stop,opacity(headerInk(mid+gap),endAlpha(mid+gap)),opacity(headerInk(stop),terminal ? 0.0 : endAlpha(stop)));
                        }
                    }
                } else if (inHierarchy) {
                    vertical(subX,y0,y1,opacity(previousInk,endAlpha(y0)),opacity(mainInk,endAlpha(y1)));
                } else if (trailing) {
                    const qreal initial = solid ? 1.0 : fading ? faint : 1.0;
                    if (returnRow && canBend) {
                        QPainterPath path; path.moveTo(subX,y0);
                        if (transition == 2) path.cubicTo(subX,y0+returnRun*0.5,mainX,y0+returnRun*0.5,mainX,y0+returnRun);
                        else path.lineTo(mainX,y0+returnRun);
                        stroke(path,y0,y0+returnRun,opacity(previousInk,initial),opacity(mainInk,initial));
                    }
                    const qreal top = std::max(y0,fadeStart), bottom = y1;
                    vertical(mainX,top,bottom, returnRow && !canBend ? previousInk : mainInk, mainInk);
                } else if (firstSub >= 0) {
                    if (solid || fading) vertical(mainX,y0,y1,opacity(mainInk,approachAlpha(y0)),opacity(mainInk,approachAlpha(y1)));
                } else {
                    // Standalone fixed lengths describe the visible segment,
                    // not a fade distance measured backward from the group end.
                    if (!fading) {
                        vertical(mainX,y0,y1,opacity(mainInk,0.7),opacity(mainInk,0.7));
                    } else if (fadeLength > 0) {
                        const qreal top = std::max(y0,start);
                        const qreal bottom = std::min(y1,start+fadeLength);
                        const qreal normalSpan = maximum == 0 ? fadeLength * Settings::instance().mainFadeRange() / 100.0 : fadeLength;
                        const qreal span = normalSpan;
                        const qreal reinforcement = maximum == 0 && span > 0 && dragFeedbackActive(mainId)
                            ? feedbackStrength(fadeAvailable, Settings::instance().mainFadeRange(), 1) : 0;
                        const qreal onset = start + fadeLength - span;
                        const auto alpha = [&](qreal y) {
                            return span <= 0 ? qreal(0.7) : 0.7*reinforcedDragAlpha(1.0-std::clamp((y-onset)/span,qreal(0),qreal(1)),reinforcement);
                        };
                        if (bottom > top) {
                            if (onset > top && onset < bottom) {
                                vertical(mainX,top,onset,opacity(mainInk,alpha(top)),opacity(mainInk,alpha(onset)));
                                vertical(mainX,onset,bottom,opacity(mainInk,alpha(onset)),opacity(mainInk,alpha(bottom)));
                            } else vertical(mainX,top,bottom,opacity(mainInk,alpha(top)),opacity(mainInk,alpha(bottom)));
                        }
                    }
                }
                if (y0 == start && (Settings::instance().mainIdentifier() & 2) && (solid || fading))
                    painter->fillRect(QRectF(mainX-5.0,start,10.0,width),opacity(mainInk,hierarchy.active ? hierarchy.alpha(start) : solid ? 1.0 : 0.7));
            }
        }
    }
    if (m_view->hasCollapsibleSeparators() && m_view->sortOrder() == Qt::AscendingOrder &&
        m_view->sortColumn() == ModList::COL_PRIORITY && !modInfo->isSeparator()) {
        const int guides = Settings::instance().visualGuides();
        const auto parent = index.parent();
        const auto parentMod = parent.isValid() ? ModInfo::getByIndex(parent.data(ModList::IndexRole).toInt()) : QSharedPointer<ModInfo>{};
        if (guides && parentMod && parentMod->isSeparator() && getNest(parentMod) == 1) {
            const bool last = index.row() == index.model()->rowCount(parent) - 1;
            const int colorMode = Settings::instance().guideColor();
            const qreal guideWidth = Settings::instance().guideThickness();
            const QColor normalLine = normalGuideColor(colorMode, option.palette);
            const QColor line = Plugin::s_previewOwners.contains(parent.data(ModList::IndexRole).toInt()) ? QColor(220, 65, 65) : Plugin::s_previewReceiving.contains(parent.data(ModList::IndexRole).toInt()) ? QColor(121, 198, 139) : normalLine;
            const auto nameIndex = index.sibling(index.row(), ModList::COL_NAME);
            const QRect nameRect = m_view->visualRect(nameIndex);
            const QRect parentRect = m_view->visualRect(parent.sibling(parent.row(), ModList::COL_NAME));
            const int branchWidth = indentSize == 0 ? nameRect.height() : indentSize;
            const qreal centerX = branchCenterX(parentRect.left(), branchWidth);
            const int x = static_cast<int>(std::floor(centerX));
            const qreal guideLeft = centerX - guideWidth / 2.0;
            const qreal y = option.rect.bottom() + 1.0 - guideWidth;
            painter->save();
            // The name delegate also paints the branch gutter, which is outside
            // the normal item rectangle when indentation is enabled.
            QRect guideClip = option.rect;
            if (index.column() == ModList::COL_NAME)
                guideClip.setLeft(std::min(guideClip.left(), x - 1));
            painter->setClipRect(guideClip, Qt::IntersectClip);
            painter->setRenderHint(QPainter::Antialiasing, true);
            if (index.column() == ModList::COL_NAME && (guides & 2)) {
                const auto normalHierarchy = hierarchyFadeFor(m_view,parent.parent());
                const qreal hierarchyAvailable = normalHierarchy.end - m_view->visualRect(parent.parent()).bottom()-1.0;
                const auto hierarchy = dragFeedbackActive(parent.data(ModList::IndexRole).toInt())
                    ? adjustedHierarchyFade(normalHierarchy, hierarchyAvailable) : normalHierarchy;
                const bool terminal = guides == 2 && !parent.sibling(parent.row()+1, ModList::COL_NAME).isValid();
                if (hierarchy.active) {
                    painter->fillRect(QRectF(guideLeft, option.rect.top(), guideWidth, option.rect.height()), hierarchy.brush(line,centerX));
                } else if (terminal && Settings::instance().hierarchyFadeLength() >= 0) {
                    const auto first = index.model()->index(0, ModList::COL_NAME, parent);
                    const auto final = index.model()->index(index.model()->rowCount(parent)-1, ModList::COL_NAME, parent);
                    const qreal bottom = m_view->visualRect(final).bottom()+1.0;
                    const qreal available = std::max(qreal(1), bottom-m_view->visualRect(first).top());
                    const int maximum = Settings::instance().hierarchyFadeLength();
                    const qreal normalSpan = maximum == 0 ? available * Settings::instance().hierarchyFadeRange() / 100.0 : std::min(available, qreal(maximum));
                    const qreal reinforcement = maximum == 0 && normalSpan > 0 && dragFeedbackActive(parent.data(ModList::IndexRole).toInt())
                        ? feedbackStrength(available, Settings::instance().hierarchyFadeRange(), 3) : 0;
                    const HierarchyFade terminalFade{bottom-std::max(qreal(1),normalSpan),bottom,normalSpan > 0,reinforcement};
                    painter->fillRect(QRectF(guideLeft, option.rect.top(), guideWidth, option.rect.height()), terminalFade.brush(line,centerX));
                } else {
                    painter->fillRect(QRectF(guideLeft, option.rect.top(), guideWidth, option.rect.height()), line);
                }
            }
            int boundaryStyle = 3;
            QModelIndex transitionNext;
            bool dynamicBoundary = guides == 1; // Preserve Boundary Lines mode.
            if (last && guides == 3) {
                const int adjacent = Settings::instance().adjacentBoundary();
                boundaryStyle = adjacent;
                if (adjacent == 4) {
                    // Inspect the next direct child of the main separator, not
                    // a child of the current sub-separator or a root-level row.
                    const auto main = parent.parent();
                    const auto next = main.isValid()
                        ? index.model()->index(parent.row() + 1, ModList::COL_NAME, main)
                        : QModelIndex{};
                    const auto nextId = next.data(ModList::IndexRole);
                    const auto nextMod = next.isValid() && nextId.isValid()
                        ? ModInfo::getByIndex(nextId.toInt()) : QSharedPointer<ModInfo>{};
                    dynamicBoundary = nextMod && !nextMod->isSeparator() &&
                        !nextMod->isBackup() && !nextMod->isOverwrite();
                    boundaryStyle = dynamicBoundary ? 3 : 0;
                    if (dynamicBoundary) transitionNext = next;
                }
                if (Plugin::s_previewOwners.contains(parent.data(ModList::IndexRole).toInt()) ||
                    Plugin::s_previewReceiving.contains(parent.data(ModList::IndexRole).toInt()))
                    boundaryStyle = std::min(3, boundaryStyle + 1);
            }
            if (last && (guides & 1) && nameRect.isValid() && boundaryStyle != 0) {
                const qreal boundaryScale = boundaryStyle == 1 ? 0.3 : boundaryStyle == 2 ? 0.6 : 1.0;
                QColor boundaryInk = line;
                const bool preview = Plugin::s_previewOwners.contains(parent.data(ModList::IndexRole).toInt()) || Plugin::s_previewReceiving.contains(parent.data(ModList::IndexRole).toInt());
                if (guides & 2) {
                    const auto normalHierarchy = hierarchyFadeFor(m_view,parent.parent());
                    const qreal hierarchyAvailable = normalHierarchy.end - m_view->visualRect(parent.parent()).bottom()-1.0;
                    const auto hierarchy = dragFeedbackActive(parent.data(ModList::IndexRole).toInt())
                        ? adjustedHierarchyFade(normalHierarchy, hierarchyAvailable) : normalHierarchy;
                    boundaryInk.setAlphaF(static_cast<float>(hierarchy.alpha(y)));
                }
                QColor clear = boundaryInk; clear.setAlpha(0);
                const int right = m_view->viewport()->width();
                const auto priorityIndex = index.sibling(index.row(), ModList::COL_PRIORITY);
                const QRect priorityRect = m_view->visualRect(priorityIndex);
                QStyleOptionViewItem priorityOpt(option);
                priorityOpt.rect = priorityRect;
                initStyleOption(&priorityOpt, priorityIndex);
                const auto* widget = option.widget;
                const auto* style = widget ? widget->style() : QApplication::style();
                const QRect priorityTextArea = style->subElementRect(QStyle::SE_ItemViewItemText, &priorityOpt, widget);
                const QSize priorityTextSize(priorityOpt.fontMetrics.horizontalAdvance(priorityOpt.text), priorityOpt.fontMetrics.height());
                const QRect priorityTextRect = QStyle::alignedRect(priorityOpt.direction, priorityOpt.displayAlignment, priorityTextSize, priorityTextArea);
                // Fixed lengths share a geometry-only reference. Dynamic
                // boundaries retain the previous text-dependent appearance.
                const int priorityAnchor = dynamicBoundary ? priorityTextRect.left() : priorityRect.left();
                const int rightStart = std::clamp(priorityAnchor - 25, x + 1, std::max(x + 1, right - 1));
                const int textWidth = dynamicBoundary ? option.fontMetrics.horizontalAdvance(nameIndex.data(Qt::DisplayRole).toString()) : 0;
                const bool averaged = !preview && transitionNext.isValid() && Settings::instance().adaptiveTransition();
                QStyleOptionViewItem nextOpt(option);
                if (averaged) initStyleOption(&nextOpt,transitionNext);
                const int nextWidth = averaged ? nextOpt.fontMetrics.horizontalAdvance(nextOpt.text) : 0;
                const int targetLeftEnd = averaged ? nameRect.left() + (textWidth + nextWidth)/2 + 24 : dynamicBoundary
                    ? nameRect.left() + textWidth + 24 + 80
                    : x + 250;
                const int fullLeftEnd = std::min({nameRect.right() + 1, targetLeftEnd, rightStart - 8});
                const qreal leftEnd = guideLeft + (fullLeftEnd - guideLeft) * boundaryScale;
                if (leftEnd > x) {
                    QLinearGradient left(guideLeft, y, leftEnd, y);
                    left.setColorAt(0, boundaryInk); left.setColorAt(averaged ? 0.5 : 0.35, boundaryInk); left.setColorAt(1, clear);
                    painter->fillRect(QRectF(guideLeft, y, leftEnd - guideLeft, guideWidth), QBrush(left));
                }
                if (right > rightStart && !m_view->header()->isSectionHidden(ModList::COL_PRIORITY)) {
                    const qreal scaledRightStart = right - (right - rightStart) * boundaryScale;
                    QLinearGradient rightGradient(scaledRightStart, y, right, y);
                    rightGradient.setColorAt(0, clear);
                    // Scale the fade stops with the segment, not the unscaled priority text.
                    rightGradient.setColorAt(std::clamp(double(priorityAnchor - rightStart) / (right - rightStart), 0.05, 1.0), boundaryInk);
                    rightGradient.setColorAt(1, boundaryInk);
                    painter->fillRect(QRectF(scaledRightStart, y, right - scaledRightStart, guideWidth), QBrush(rightGradient));
                }
            }
            painter->restore();
        }
    }

	if (index.column() == 0 && modInfo->isSeparator()) {
		QRect rect(opt.rect);
		rect.adjust(5, 0, 5, 0);
		// Clean variant: nesting is stored in separator metadata (getNest),
		// not in the displayed name. Do not paint visible depth markers.
		QString str;

		if (Settings::instance().alwaysShowSize()) {
			str = "(" + QString::number(index.model()->rowCount(index)) + ")";
		}
		painter->save();
		painter->setPen(QPen(opt.palette.brush(QPalette::Text).color()));
		painter->drawText(rect, Qt::AlignVCenter | Qt::AlignLeft, str);
		painter->restore();
	}
}

}; // namespace SubSeparator::Override
