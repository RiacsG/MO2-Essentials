#include "plugin.h"

#include <QAbstractProxyModel>
#include <QToolButton>
#include <QSignalBlocker>
#include <QEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QDragLeaveEvent>
#include <QCoreApplication>
#include <QSizePolicy>
#include <QComboBox>
#include <QSlider>
#include <QFormLayout>
#include <QLabel>
#include <QScreen>
#include <QGuiApplication>
#include <QPainterPath>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QIcon>
#include <QPixmap>
#include <cmath>
#include <QTimer>
#include <QElapsedTimer>
#include <QApplication>
#include <QToolTip>
#include <QKeySequence>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QAction>
#include <QWidgetAction>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStyleOptionMenuItem>
#include <QStyleOptionSlider>
#include <QStyleOptionFocusRect>
#include <QStyle>
#include <QPainter>
#include <QPointer>
#include <QPersistentModelIndex>
#include <QFrame>
#include <QCursor>
#include <QEnterEvent>
#include <QShowEvent>
#include <QHideEvent>
#include <algorithm>
#include <map>
#include <QItemSelectionModel>
#include <QWidget>
#include <QMimeData>
#include <memory>
#include <unordered_set>

#include <log.h>
#include <report.h>
#include <versioninfo.h>

#include <mo.h>

#include "dialog.h"
#include "override.h"
#include "settings.h"
#include "debugtrace.h"
#include "dropzones.h"
#include "utils.h"

using namespace Qt::Literals::StringLiterals;

namespace SubSeparator {

namespace {
// Use the native model's virtual drop path, not the unexported bulk overload.
// Only use a real, valid anchor and a one-direction move.
template<class ProfilePtr>
bool tryNativeBatch(QAbstractItemModel* model, const ProfilePtr& profile,
                    const std::vector<int>& moving, int anchor, bool down) {
    MO2_TRACE_SCOPE("tryNativeBatch");
    MO2_TRACE(QStringLiteral("anchor=%1 down=%2 moving=%3").arg(anchor).arg(down ? 1 : 0).arg(Diagnostic::positions(profile, moving)));
    if (!model || moving.size() < 2 || anchor < 0) { MO2_TRACE(QStringLiteral("skip: missing model, insufficient items or invalid anchor")); return false; }
    const int target = profile->getModPriority(anchor);
    if (target < 0 || !model->index(anchor, 0).isValid()) { MO2_TRACE(QStringLiteral("skip: invalid anchor priority/index")); return false; }
    QModelIndexList rows;
    for (int id : moving) {
        const int priority = profile->getModPriority(id);
        if (priority < 0 || (down ? priority >= target : priority <= target)) { MO2_TRACE(QStringLiteral("skip: invalid or mixed direction")); return false; }
        const auto idx = model->index(id, 0);
        if (!idx.isValid()) { MO2_TRACE(QStringLiteral("skip: invalid source index")); return false; }
        rows.append(idx);
    }
    std::unique_ptr<QMimeData> mime(model->mimeData(rows));
    if (!mime) { MO2_TRACE(QStringLiteral("skip: no MIME data")); return false; }
    // MO2 returns false even after handling a mod drop. Caller verifies priorities.
    MO2_TRACE(QStringLiteral("native_drop begin target_priority=%1").arg(target));
    model->dropMimeData(mime.get(), Qt::MoveAction, anchor, 0, QModelIndex());
    MO2_TRACE(QStringLiteral("native_drop end anchor_priority=%1 moving=%2").arg(profile->getModPriority(anchor)).arg(Diagnostic::positions(profile, moving)));
    return true;
}

// Stabilization: use the existing native drop only for a provable, stable
// upward batch before an actual anchor. Never change the caller's desired order.
// Compare the complete priority ID sequence, not just the selected endpoints.
template<class ProfilePtr>
bool tryVerifiedUpwardBatch(QAbstractItemModel* model, const ProfilePtr& profile,
                            const std::vector<int>& moving, int anchor) {
    MO2_TRACE_SCOPE("tryVerifiedUpwardBatch");
    if (!model || moving.size() < 2 || anchor < 0) return false;
    const auto anchorMod = ModInfo::getByIndex(anchor);
    if (!anchorMod || anchorMod->isBackup() || anchorMod->isOverwrite()) return false;
    const int target = profile->getModPriority(anchor);
    if (target < 0) return false;
    int last = target;
    std::unordered_set<int> movingSet;
    for (int id : moving) {
        const auto mod = ModInfo::getByIndex(id);
        const int priority = profile->getModPriority(id);
        if (!mod || mod->isSeparator() || mod->isBackup() || mod->isOverwrite() ||
            priority <= last || !movingSet.insert(id).second) return false;
        last = priority;
    }
    std::vector<int> expected;
    int next = target;
    size_t seen = 0;
    bool foundAnchor = false;
    for (const auto& [priority, id] : profile->getAllIndexesByPriority()) {
        const int index = static_cast<int>(id);
        const int pos = static_cast<int>(priority);
        if (pos >= target && pos <= last) {
            const auto mod = ModInfo::getByIndex(index);
            if (pos != next++ || !mod || mod->isBackup() || mod->isOverwrite()) return false;
        }
        if (index == anchor) {
            expected.insert(expected.end(), moving.begin(), moving.end());
            foundAnchor = true;
        }
        if (movingSet.contains(index)) ++seen;
        else expected.push_back(index);
    }
    if (!foundAnchor || seen != moving.size() || next != last + 1) return false;
    if (!tryNativeBatch(model, profile, moving, anchor, false)) return false;
    std::vector<int> actual;
    for (const auto& entry : profile->getAllIndexesByPriority())
        actual.push_back(static_cast<int>(entry.second));
    const bool verified = actual == expected;
    MO2_TRACE(QStringLiteral("stabilization batch verified=%1 anchor=%2 count=%3").arg(verified ? 1 : 0).arg(anchor).arg(static_cast<qulonglong>(moving.size())));
    return verified;
}

// An already contiguous detached block can be in the reverse sequence of
// successive detachments (new tail before old tail). Rotate only if the current
// block is exactly suffix + prefix of the requested sequence. One stable upward
// drop of the prefix then produces the original intended order.
template<class ProfilePtr>
bool tryDetachRotation(QAbstractItemModel* model, const ProfilePtr& profile,
                       const std::vector<int>& desired, int anchor) {
    MO2_TRACE_SCOPE("tryDetachRotation");
    if (anchor < 0 || desired.size() < 3) return false;
    const int start = profile->getModPriority(anchor) - static_cast<int>(desired.size());
    if (start < 0) return false;
    const auto pivot = std::find_if(desired.begin(), desired.end(), [&](int id) {
        return profile->getModPriority(id) == start;
    });
    if (pivot == desired.end() || pivot == desired.begin()) return false;
    const auto prefixSize = static_cast<size_t>(pivot - desired.begin());
    if (prefixSize < 2) return false;
    int pos = start;
    for (auto it = pivot; it != desired.end(); ++it)
        if (profile->getModPriority(*it) != pos++) return false;
    for (auto it = desired.begin(); it != pivot; ++it)
        if (profile->getModPriority(*it) != pos++) return false;
    const std::vector<int> prefix(desired.begin(), pivot);
    MO2_TRACE(QStringLiteral("detachment rotation prefix=%1 before=%2").arg(Diagnostic::positions(profile, prefix)).arg(*pivot));
    if (!tryVerifiedUpwardBatch(model, profile, prefix, *pivot)) return false;
    for (size_t i = 0; i < desired.size(); ++i)
        if (profile->getModPriority(desired[i]) != start + static_cast<int>(i)) return false;
    return true;
}

// When the smaller retained block is scattered after the first selected mod,
// a stable upward batch can partition the existing contiguous owner range.
// Reject any layout that is not exactly the original stable partition input.
// The caller always runs its established LIS repair afterwards.
template<class ProfilePtr>
bool tryDetachRetainedBatch(QAbstractItemModel* model, const ProfilePtr& profile,
                            const std::vector<int>& remaining,
                            const std::vector<int>& detached, int start) {
    MO2_TRACE_SCOPE("tryDetachRetainedBatch");
    if (start < 0 || remaining.size() < 2 || detached.empty()) return false;
    const int end = start + static_cast<int>(remaining.size() + detached.size());
    std::unordered_set<int> ids;
    for (const auto* block : {&remaining, &detached}) {
        int prev = start - 1;
        for (int id : *block) {
            const auto mod = ModInfo::getByIndex(id);
            const int pos = profile->getModPriority(id);
            if (!mod || mod->isSeparator() || mod->isBackup() || mod->isOverwrite() ||
                pos <= prev || pos >= end || !ids.insert(id).second) return false;
            prev = pos;
        }
    }
    // Unique priorities in the exact interval are required, even for malformed input.
    int next = start;
    for (const auto& [priority, id] : profile->getAllIndexesByPriority()) {
        if (static_cast<int>(priority) < start || static_cast<int>(priority) >= end) continue;
        if (static_cast<int>(priority) != next++ || !ids.contains(static_cast<int>(id))) return false;
    }
    if (next != end) return false;
    const int anchor = detached.front();
    const int boundary = profile->getModPriority(anchor);
    const auto first = std::find_if(remaining.begin(), remaining.end(), [&](int id) {
        return profile->getModPriority(id) > boundary;
    });
    if (remaining.end() - first < 2) return false;
    const std::vector<int> moving(first, remaining.end());
    if (!tryVerifiedUpwardBatch(model, profile, moving, anchor)) return false;
    next = start;
    for (const auto* block : {&remaining, &detached})
        for (int id : *block)
            if (profile->getModPriority(id) != next++) return false;
    return true;
}

// Paint compact Quick Settings sliders; retain native input and hit geometry.
class FadeRangeSlider final : public QSlider {
public:
    FadeRangeSlider(const QColor& surface, const QColor& foreground, QWidget* parent)
        : QSlider(Qt::Horizontal, parent), m_surface(surface), m_foreground(foreground) {
        setAttribute(Qt::WA_Hover);
    }
protected:
    void paintEvent(QPaintEvent*) override {
        QStyleOptionSlider option;
        initStyleOption(&option);
        const QRect groove = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, this);
        const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
        const QColor accent = palette().color(QPalette::Highlight);
        const auto blend = [](const QColor& a, const QColor& b, qreal amount) {
            return QColor::fromRgbF(a.redF() * amount + b.redF() * (1 - amount),
                a.greenF() * amount + b.greenF() * (1 - amount),
                a.blueF() * amount + b.blueF() * (1 - amount));
        };
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        painter.setBrush(blend(m_foreground, m_surface, isEnabled() ? 0.48 : 0.22));
        const int center = handle.center().y();
        painter.drawRoundedRect(QRect(groove.left(), center - 1, groove.width(), 3), 1, 1);
        const int w = std::min(11, handle.width());
        const int h = std::min(15, handle.height());
        painter.setBrush(!isEnabled() ? blend(m_foreground, m_surface, 0.32) :
            (isSliderDown() || underMouse() || hasFocus() ? accent : blend(accent, m_surface, 0.65)));
        painter.drawRoundedRect(QRect(handle.center().x() - w / 2, center - h / 2, w, h), 2, 2);
        if (isEnabled() && hasFocus()) {
            QStyleOptionFocusRect focus;
            focus.initFrom(this);
            focus.rect = rect().adjusted(1, 1, -1, -1);
            focus.backgroundColor = m_surface;
            style()->drawPrimitive(QStyle::PE_FrameFocusRect, &focus, &painter, this);
        }
    }
    bool event(QEvent* event) override {
        const bool result = QSlider::event(event);
        if (event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverLeave ||
            event->type() == QEvent::FocusIn || event->type() == QEvent::FocusOut ||
            event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease ||
            event->type() == QEvent::EnabledChange)
            update();
        return result;
    }
private:
    QColor m_surface;
    QColor m_foreground;
};

// Keep the signature hue independent of the theme, but adapt its contrast.
class QuickSettingsButton final : public QToolButton {
public:
    explicit QuickSettingsButton(QWidget* parent) : QToolButton(parent) {}
protected:
    void paintEvent(QPaintEvent* event) override {
        const QColor surface = parentWidget() ? parentWidget()->palette().color(QPalette::Window) : palette().color(QPalette::Window);
        const QColor ink = surface.lightness() >= 128 ? QColor(69, 93, 112) : QColor(185, 204, 219);
        if (ink != m_ink) {
            m_ink = ink;
            refreshIcon(ink);
        }
        QToolButton::paintEvent(event);
    }
private:
    QColor m_ink;
    void refreshIcon(const QColor& ink) {
        QPixmap pixmap(32, 32);
        pixmap.fill(Qt::transparent);
        {
            QPainter painter(&pixmap);
            painter.setRenderHint(QPainter::Antialiasing);
            // Lucide-style Settings outline in a 24-unit coordinate system.
            painter.translate(2, 2);
            painter.scale(28.0 / 24.0, 28.0 / 24.0);
            QPainterPath gear;
            // Six identical lobes with rounded transitions, matching the preview style.
            // Build one sector and rotate it about the center for exact symmetry.
            constexpr double pi = 3.14159265358979323846;
            auto point = [&](double angle, double radius) {
                const double rad = angle * pi / 180.0;
                return QPointF(12.0 + radius * std::cos(rad), 12.0 + radius * std::sin(rad));
            };
            gear.moveTo(point(-120, 8.0));
            for (int i = 0; i < 6; ++i) {
                const double a = -120.0 + 60.0 * i;
                gear.cubicTo(point(a+8, 8.0), point(a+12, 8.0), point(a+15, 9.8));
                gear.cubicTo(point(a+18, 10.8), point(a+22, 10.8), point(a+26, 10.8));
                gear.lineTo(point(a+34, 10.8));
                gear.cubicTo(point(a+38, 10.8), point(a+42, 10.8), point(a+45, 9.8));
                gear.cubicTo(point(a+48, 8.0), point(a+52, 8.0), point(a+60, 8.0));
            }
            gear.closeSubpath();
            painter.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPath(gear);
            painter.drawEllipse(QPointF(12, 12), 3.0, 3.0);
        }
        pixmap.setDevicePixelRatio(2.0);
        setIcon(QIcon(pixmap));
    }
};

// The popup owns mouse input while open. Consume a press on its own cog
// instead of allowing Qt to replay that press after the menu closes.
class QuickSettingsMenu final : public QMenu {
public:
    explicit QuickSettingsMenu(QToolButton* button) : QMenu(button), m_button(button) {}
protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (m_button && event->button() == Qt::LeftButton &&
            !rect().contains(event->position().toPoint()) &&
            m_button->rect().contains(m_button->mapFromGlobal(event->globalPosition().toPoint()))) {
            setAttribute(Qt::WA_NoMouseReplay);
            event->accept();
            close();
            return;
        }
        QMenu::mousePressEvent(event);
    }
private:
    QPointer<QToolButton> m_button;
};

// Presets are settings snapshots, not operating modes. No movement or history writes.
struct QuickPresetValues {
    int guideMode;
    int ownership;
    int identifier;
    int directNesting;
};
static constexpr QuickPresetValues quickPresetValues(int preset) {
    return preset == 2 ? QuickPresetValues{3, 1, 1, 0} :
           preset == 1 ? QuickPresetValues{2, 0, 0, 0} : QuickPresetValues{0, 0, 0, 0};
}
struct QuickGuideAvailability {
    bool hierarchy;
    bool anyGuides;
    bool adjacent;
    bool adaptive;
};
static constexpr QuickGuideAvailability quickGuideAvailability(int mode, int adjacent) {
    return {(mode & 2) != 0, mode != 0, mode == 3, mode == 3 && adjacent == 4};
}

// Local tooltip scheduling for our HUD only. Qt's automatic tooltip sleep
// interval can otherwise reveal the next setting immediately after the first.
// Retain native QToolTip rendering; do not change application styles or timing.
class QuickSettingsTooltips final : public QObject {
public:
    QuickSettingsTooltips(QMenu* popup, QWidget* panel) :
        QObject(popup), m_popup(popup), m_panel(panel) {
        for (auto* widget : panel->findChildren<QWidget*>()) {
            if (!widget->toolTip().isEmpty()) {
                widget->setProperty("essentialsHoverDescription", widget->toolTip());
                widget->setToolTip(QString());
            }
            widget->installEventFilter(this);
        }
        panel->installEventFilter(this);
        popup->installEventFilter(this);
        m_timer.setInterval(40);
        m_timer.setTimerType(Qt::PreciseTimer);
        connect(&m_timer, &QTimer::timeout, this, [this]() { updateHover(); });
        connect(popup, &QMenu::aboutToHide, this, [this]() { stop(); });
    }
    ~QuickSettingsTooltips() override { stop(); }
    void start() {
        if (m_popup && m_popup->isVisible()) {
            m_timer.start();
            updateHover();
        }
    }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        switch (event->type()) {
        case QEvent::ToolTip:
            // Suppress native automatic requests only on our installed widgets.
            return true;
        case QEvent::MouseButtonPress:
        case QEvent::MouseButtonDblClick:
        case QEvent::Wheel:
        case QEvent::KeyPress:
            cancel();
            break;
        case QEvent::Leave:
        case QEvent::Hide:
            if (watched == m_popup.data() || watched == m_panel.data() ||
                watched == m_target.data()) cancel();
            break;
        default: break;
        }
        return QObject::eventFilter(watched, event);
    }
private:
    static constexpr qint64 HoverDelayMs = 1250;
    void cancel() {
        // QToolTip is a shared Qt service. Only dismiss a tip we displayed.
        if (!m_shownText.isEmpty() && QToolTip::isVisible() &&
            QToolTip::text() == m_shownText) QToolTip::hideText();
        m_shownText.clear();
        m_target.clear();
        m_elapsed.invalidate();
        m_displayed = false;
    }
    void stop() { m_timer.stop(); cancel(); }
    void updateHover() {
        if (!m_popup || !m_panel || !m_popup->isVisible() ||
            !m_panel->isVisible() || QApplication::activePopupWidget() != m_popup.data() ||
            QGuiApplication::applicationState() != Qt::ApplicationActive ||
            QGuiApplication::mouseButtons() != Qt::NoButton) {
            cancel();
            return;
        }
        const QPoint globalPos = QCursor::pos();
        const QPoint localPos = m_panel->mapFromGlobal(globalPos);
        QWidget* target = m_panel->rect().contains(localPos) ? m_panel->childAt(localPos) : nullptr;
        QString description;
        while (target && target != m_panel.data()) {
            description = target->property("essentialsHoverDescription").toString();
            if (!description.isEmpty()) break;
            target = target->parentWidget();
        }
        if (!target || description.isEmpty() || !target->isVisible() || !target->isEnabled()) {
            cancel();
            return;
        }
        if (target != m_target.data() || !m_elapsed.isValid()) {
            cancel();
            m_target = target;
            m_elapsed.start();
            return;
        }
        if (!m_displayed && m_elapsed.elapsed() >= HoverDelayMs) {
            QToolTip::showText(globalPos, description, target, target->rect());
            m_shownText = description;
            m_displayed = true;
        }
    }
    QPointer<QMenu> m_popup;
    QPointer<QWidget> m_panel;
    QPointer<QWidget> m_target;
    QTimer m_timer;
    QElapsedTimer m_elapsed;
    QString m_shownText;
    bool m_displayed = false;
};

// Quick Settings foundation: use the existing profile layout and setting keys.
void installQuickSettings(QWidget* window, MOBase::IOrganizer* organizer) {
    if (!window || window->findChild<QToolButton*>(QStringLiteral("essentialsQuickSettings"))) return;
    auto* anchor = window->findChild<QWidget*>(QStringLiteral("listOptionsBtn"));
    if (!anchor || !anchor->parentWidget()) return;
    auto* layout = window->findChild<QHBoxLayout*>(QStringLiteral("horizontalLayout_6"));
    if (!layout || layout->indexOf(anchor) < 0) return;
    auto* button = new QuickSettingsButton(anchor->parentWidget());
    button->setObjectName(QStringLiteral("essentialsQuickSettings"));
    button->setToolTip(QObject::tr("MO2 Essentials — Quick Settings"));
    button->setAccessibleName(QObject::tr("Quick Settings"));
    button->setAutoRaise(true);
    button->setCheckable(true);
    button->setIconSize(QSize(16, 16));
    // The native list options anchor is a QPushButton, not a QToolButton.
    // Match its preferred height without stretching the profile toolbar.
    const int buttonHeight = std::max(18, anchor->sizeHint().height());
    button->setFixedSize(buttonHeight, buttonHeight);
    // Both widgets use the same layout center; explicitly align the native anchor.
    layout->setAlignment(anchor, Qt::AlignVCenter);
    // Preserve the theme's native hover/checked colors; only round the surface.
    button->setStyleSheet(anchor->styleSheet() + QStringLiteral(
        "\nQToolButton#essentialsQuickSettings { border-radius: 5px; padding: 0px; }"
        " QToolButton#essentialsQuickSettings:!hover:!checked { background: transparent; border-color: transparent; }"
        " QToolButton#essentialsQuickSettings:hover, QToolButton#essentialsQuickSettings:checked { border-radius: 5px; }"));
    layout->insertWidget(layout->indexOf(anchor), button, 0, Qt::AlignVCenter);
    button->setVisible(organizer->isPluginEnabled(Plugin::NAME));
    const QPointer<QToolButton> guard(button);
    organizer->onPluginEnabled([guard](auto* plugin) { if (guard && plugin->name() == Plugin::NAME) guard->show(); });
    organizer->onPluginDisabled([guard](auto* plugin) { if (guard && plugin->name() == Plugin::NAME) guard->hide(); });
    QObject::connect(button, &QToolButton::clicked, button, [button, organizer](bool checked) {
        // Also handle platforms that deliver a click directly to the cog.
        for (auto* existing : button->findChildren<QMenu*>(QStringLiteral("essentialsQuickPopup"), Qt::FindDirectChildrenOnly)) {
            if (existing->isVisible()) {
                existing->close();
                button->setChecked(false);
                return;
            }
        }
        if (!checked) return;
        auto* popup = new QuickSettingsMenu(button);
        popup->setAttribute(Qt::WA_DeleteOnClose);
        popup->setObjectName(QStringLiteral("essentialsQuickPopup"));
        // Use the polished native menu surface instead of the unthemed Window palette.
        QMenu nativeMenu(button);
        nativeMenu.ensurePolished();
        const QColor foreground = nativeMenu.palette().color(QPalette::WindowText);
        QColor surface = nativeMenu.palette().color(QPalette::Window);
        // Some MO2 stylesheets set text but leave the underlying Qt palette light.
        const bool dark = foreground.lightness() > 128;
        if ((surface.lightness() < 128) != dark)
            surface = dark ? QColor(41, 41, 41) : QColor(245, 245, 245);
        const QColor edge = dark ? surface.lighter(150) : surface.darker(125);
        popup->setWindowFlags(popup->windowFlags() | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
        popup->setAttribute(Qt::WA_TranslucentBackground);
        popup->setStyleSheet(QStringLiteral("QMenu#essentialsQuickPopup { background-color: %1; border: 1px solid %2; border-radius: 10px; padding: 8px; } QMenu#essentialsQuickPopup QLabel { color: %3; background: transparent; }")
            .arg(surface.name(), edge.name(), foreground.name()));
        auto* action = new QWidgetAction(popup);
        auto* panel = new QWidget(popup);
        panel->setObjectName(QStringLiteral("essentialsQuickPanel"));
        panel->setStyleSheet(QStringLiteral("QWidget#essentialsQuickPanel { background: transparent; border: none; }"
            " QWidget#essentialsQuickPanel QComboBox { border-radius: 5px; }"));
        auto* outer = new QVBoxLayout(panel);
        outer->setContentsMargins(8, 6, 8, 6);
        outer->setSpacing(8);
        // The panel and its QMenu must share one explicit geometry calculation.
        // A fixed-size layout constraint otherwise changes the panel width when
        // conditional rows disappear, independently of the menu action rectangle.
        outer->setSizeConstraint(QLayout::SetNoConstraint);
        panel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        auto addDivider = [&](QVBoxLayout* target) {
            auto* line = new QFrame(panel);
            line->setFixedHeight(1);
            line->setStyleSheet(QStringLiteral("background-color: %1; border: none;").arg(edge.name()));
            target->addWidget(line);
        };
        auto* heading = new QLabel(QObject::tr("MO2 Essentials"), panel);
        auto font = heading->font(); font.setBold(true); heading->setFont(font);
        auto* header = new QHBoxLayout;
        auto* titleBlock = new QVBoxLayout;
        titleBlock->setContentsMargins(0, 0, 0, 0);
        titleBlock->setSpacing(0);
        titleBlock->addWidget(heading);
        header->addLayout(titleBlock, 1);
        auto* reset = new QToolButton(panel);
        reset->setText(QStringLiteral("↺"));
        reset->setToolTip(QObject::tr("Reset to Defaults"));
        reset->setAccessibleName(QObject::tr("Reset to Defaults"));
        reset->setAutoRaise(true);
        header->addWidget(reset, 0, Qt::AlignTop);
        outer->addLayout(header);
        auto* revisionLabel = new QLabel(QObject::tr("Revision %1").arg(QStringLiteral(MO2_ESSENTIALS_REVISION)), panel);
        auto revisionFont = revisionLabel->font();
        if (revisionFont.pointSizeF() > 1.0) revisionFont.setPointSizeF(revisionFont.pointSizeF() * 0.595);
        revisionLabel->setFont(revisionFont);
        QColor revisionColor = foreground;
        revisionColor.setAlpha(175);
        revisionLabel->setStyleSheet(QStringLiteral("color: %1;").arg(revisionColor.name(QColor::HexArgb)));
        titleBlock->addWidget(revisionLabel);
        addDivider(outer);
        // One shared two-column grid keeps both full-width sections aligned.
        auto* sections = new QGridLayout;
        sections->setContentsMargins(0, 0, 0, 0);
        sections->setHorizontalSpacing(24);
        sections->setVerticalSpacing(8);
        sections->setColumnStretch(0, 1);
        sections->setColumnStretch(1, 1);
        outer->addLayout(sections);
        auto* visualHeading = new QVBoxLayout;
        auto* guideColumn = new QVBoxLayout;
        auto* fadeColumn = new QVBoxLayout;
        auto* organizationDivider = new QVBoxLayout;
        auto* organizationHeading = new QVBoxLayout;
        auto* placementColumn = new QVBoxLayout;
        auto* orderingColumn = new QVBoxLayout;
        sections->addLayout(visualHeading, 0, 0, 1, 2);
        sections->addLayout(guideColumn, 1, 0, Qt::AlignTop);
        sections->addLayout(fadeColumn, 1, 1, Qt::AlignTop);
        sections->addLayout(organizationDivider, 2, 0, 1, 2);
        sections->addLayout(organizationHeading, 3, 0, 1, 2);
        sections->addLayout(placementColumn, 4, 0, Qt::AlignTop);
        sections->addLayout(orderingColumn, 4, 1, Qt::AlignTop);
        for (auto* sectionLayout : {visualHeading, guideColumn, fadeColumn,
                                    organizationDivider, organizationHeading,
                                    placementColumn, orderingColumn}) {
            sectionLayout->setContentsMargins(0, 0, 0, 0);
            sectionLayout->setSpacing(0);
        }
        addDivider(organizationDivider);
        auto* form = organizationHeading;
        auto addSection = [&](const QString& title, const QString& description) {
            auto* label = new QLabel(title, panel);
            auto sectionFont = label->font(); sectionFont.setBold(true); label->setFont(sectionFont);
            label->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            form->addWidget(label);
            form->addSpacing(4);
            auto* detail = new QLabel(description, panel);
            detail->setWordWrap(true);
            detail->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            detail->setMinimumWidth(200);
            form->addWidget(detail);
        };
        std::map<QComboBox*, QLabel*> choiceCaptions;
        auto addChoice = [&](const QString& label, const QString& key, const QStringList& choices, const QString& tooltip, int first = 0, int fallback = 0, const QList<int>& ids = {}, bool hasFadeRange = false) {
            auto* combo = new QComboBox(panel);
            for (int i = 0; i < choices.size(); ++i)
                combo->addItem(choices.at(i), ids.isEmpty() ? first + i : ids.at(i));
            combo->setProperty("essentialsSettingKey", key);
            const auto storedValue = organizer->pluginSetting(Plugin::NAME, key);
            const int stored = storedValue.isValid() ? storedValue.toInt() : fallback;
            const int index = combo->findData(stored);
            combo->setCurrentIndex(index >= 0 ? index : std::max(0, combo->findData(fallback)));
            auto* caption = new QLabel(label, panel);
            caption->setToolTip(tooltip);
            caption->setBuddy(combo);
            choiceCaptions.emplace(combo, caption);
            combo->setToolTip(tooltip);
            caption->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
            form->addWidget(caption);
            form->addSpacing(4);
            form->addWidget(combo);
            if (!hasFadeRange) form->addSpacing(10);
            QObject::connect(combo, &QComboBox::currentIndexChanged, combo, [organizer, key, combo](int index) {
                if (index >= 0) organizer->setPluginSetting(Plugin::NAME, key, combo->itemData(index));
            });
            return combo;
        };
        addSection(QObject::tr("Organization"), QObject::tr("Control how mods and separators behave."));
        form = placementColumn;
        addChoice(QObject::tr("Detachment placement"), QString::fromLatin1(Settings::keys::dragDropBehavior), {QObject::tr("Above sub-separators"), QObject::tr("Below sub-separators")}, QObject::tr("Choose where ordinary mods are placed when moved out of sub-separators."), 0, 1);
        form = orderingColumn;
        addChoice(QObject::tr("Detachment ordering"), QString::fromLatin1(Settings::keys::detachmentOrdering), {QObject::tr("Original priority"), QObject::tr("Detachment sequence")}, QObject::tr("Choose whether detached mods follow their original priority or the order in which they were detached."), 0, 1);
        auto* ownershipColumn = new QVBoxLayout;
        auto* nestingColumn = new QVBoxLayout;
        for (auto* column : {ownershipColumn, nestingColumn}) {
            column->setContentsMargins(0, 0, 0, 0);
            column->setSpacing(0);
        }
        sections->addLayout(ownershipColumn, 5, 0, Qt::AlignTop);
        sections->addLayout(nestingColumn, 5, 1, Qt::AlignTop);
        form = ownershipColumn;
        addChoice(QObject::tr("Separator group behavior"), QString::fromLatin1(Settings::keys::separatorOwnership),
            {QObject::tr("Automatic adoption"), QObject::tr("Preserve membership")}, QObject::tr("Automatic adoption includes eligible additional mods when moving complete separator groups. Preserve membership retains the existing group movement behavior without automatically adding newly acquired positional members to the selection."), 0, 0, {1, 0});
        form = nestingColumn;
        addChoice(QObject::tr("Direct separator nesting"), QString::fromLatin1(Settings::keys::directSeparatorNesting),
            {QObject::tr("Enabled"), QObject::tr("Disabled")}, QObject::tr("Allow eligible separators to nest when dropped directly onto a main separator. Does not affect ordinary mod drops, between-row reordering, context menus or nesting hotkeys."), 0, 0, {1, 0});
#if MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR
        auto* experimentalSection = new QVBoxLayout;
        experimentalSection->setContentsMargins(0, 0, 0, 0);
        experimentalSection->setSpacing(0);
        sections->addLayout(experimentalSection, 6, 0, 1, 2);
        form = experimentalSection;
        addDivider(experimentalSection);
        experimentalSection->addSpacing(8);
        addSection(QObject::tr("Experimental"), QObject::tr("Experimental visual transitions."));
        addChoice(QObject::tr("Drag Color Transition"), QString::fromLatin1(Settings::keys::dragColorTransition), {QObject::tr("Current"), QObject::tr("Extended")}, QObject::tr("Choose how drag feedback colors transition along guides."));
#endif
        form = visualHeading;
        addSection(QObject::tr("Visual Layout"), QObject::tr("Customize your mod list's visual hierarchy."));
        form = guideColumn;
        auto* guideModeCombo = addChoice(QObject::tr("Guide mode"), QString::fromLatin1(Settings::keys::visualGuides), {QObject::tr("Combined"), QObject::tr("Hierarchy guides"), QObject::tr("Boundary lines"), QObject::tr("None")}, QObject::tr("Choose hierarchy guides, boundary lines, both, or neither."), 0, 0, {3, 2, 1, 0});
        auto* guideShapeCombo = addChoice(QObject::tr("Guide shape"), QString::fromLatin1(Settings::keys::guideTransition), {QObject::tr("Smooth curve"), QObject::tr("Angled"), QObject::tr("Disconnected")}, QObject::tr("Choose the shape connecting main separators and sub-separators."), 0, 2, {2, 1, 0});
        auto* adjacentCombo = addChoice(QObject::tr("Adjacent boundaries"), QString::fromLatin1(Settings::keys::adjacentBoundary), {QObject::tr("Adaptive"), QObject::tr("Full"), QObject::tr("Medium"), QObject::tr("Short"), QObject::tr("None")}, QObject::tr("Choose the length of boundary lines between adjacent sub-separators when Combined guides are active."), 0, 4, {4, 3, 2, 1, 0}, true);
        // Coalesce conditional visibility changes (including reset) into one fit.
        auto* resizeTimer = new QTimer(popup);
        resizeTimer->setSingleShot(true);
        std::vector<QWidget*> conditionalRows;
        const QColor muted = QColor::fromRgbF(
            foreground.redF() * 0.75 + surface.redF() * 0.25,
            foreground.greenF() * 0.75 + surface.greenF() * 0.25,
            foreground.blueF() * 0.75 + surface.blueF() * 0.25);
        auto compactFont = [](QFont controlFont) {
            if (controlFont.pointSizeF() > 1.0) controlFont.setPointSizeF(controlFont.pointSizeF() * 0.9);
            else if (controlFont.pixelSize() > 1) controlFont.setPixelSize(std::max(1, qRound(controlFont.pixelSize() * 0.9)));
            return controlFont;
        };
        auto styleSubordinateLabel = [&](QLabel* label) {
            label->setFont(compactFont(label->font()));
            label->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg(muted.name()));
        };
        // This is the existing setting, not a new adaptive algorithm or a new key.
        auto* adaptiveRow = new QWidget(panel);
        auto* adaptiveLayout = new QHBoxLayout(adaptiveRow);
        adaptiveLayout->setContentsMargins(8, 3, 0, 0);
        adaptiveLayout->setSpacing(5);
        auto* adaptiveCaption = new QLabel(QObject::tr("Adaptive Transition"), adaptiveRow);
        styleSubordinateLabel(adaptiveCaption);
        auto* adaptiveCombo = new QComboBox(adaptiveRow);
        adaptiveCombo->setFont(compactFont(adaptiveCombo->font()));
        adaptiveCombo->addItem(QObject::tr("Enabled"), 1);
        adaptiveCombo->addItem(QObject::tr("Disabled"), 0);
        const QString adaptiveKey = QString::fromLatin1(Settings::keys::adaptiveTransition);
        adaptiveCombo->setProperty("essentialsSettingKey", adaptiveKey);
        const auto adaptiveStored = organizer->pluginSetting(Plugin::NAME, adaptiveKey);
        const int adaptiveIndex = adaptiveCombo->findData(adaptiveStored.isValid() ? adaptiveStored.toInt() : 1);
        adaptiveCombo->setCurrentIndex(adaptiveIndex >= 0 ? adaptiveIndex : adaptiveCombo->findData(1));
        const auto adaptiveTip = QObject::tr("Enable the adaptive boundary transition between adjacent sub-separators when Adaptive is selected.");
        adaptiveCaption->setToolTip(adaptiveTip);
        adaptiveCombo->setToolTip(adaptiveTip);
        adaptiveRow->setToolTip(adaptiveTip);
        adaptiveCaption->setBuddy(adaptiveCombo);
        adaptiveCombo->setAccessibleName(adaptiveCaption->text());
        adaptiveLayout->addWidget(adaptiveCaption);
        adaptiveLayout->addWidget(adaptiveCombo, 1);
        form->addWidget(adaptiveRow);
        conditionalRows.push_back(adaptiveRow);
        form->addSpacing(10);
        auto updateAdaptiveVisibility = [adaptiveRow, adjacentCombo, resizeTimer]() {
            adaptiveRow->setVisible(adjacentCombo->currentData().toInt() == 4);
            resizeTimer->start(0);
        };
        updateAdaptiveVisibility();
        QObject::connect(adjacentCombo, &QComboBox::currentIndexChanged, adaptiveRow, updateAdaptiveVisibility);
        QObject::connect(adaptiveCombo, &QComboBox::currentIndexChanged, adaptiveCombo, [organizer, adaptiveKey, adaptiveCombo](int index) {
            if (index >= 0) organizer->setPluginSetting(Plugin::NAME, adaptiveKey, adaptiveCombo->itemData(index));
        });
        auto addFadeRange = [&](QComboBox* combo, const QString& key) {
            auto* row = new QWidget(panel);
            auto* line = new QHBoxLayout(row);
            auto* caption = new QLabel(QObject::tr("Fade Range"), row);
            auto* slider = new FadeRangeSlider(surface, foreground, row);
            slider->setRange(0, 100);
            slider->setSingleStep(5);
            slider->setTracking(false);
            slider->setProperty("essentialsFadeRangeKey", key);
            const auto stored = organizer->pluginSetting(Plugin::NAME, key);
            slider->setValue(stored.isValid() ? std::clamp(stored.toInt(), 0, 100) : 40);
            auto* value = new QLabel(row);
            const auto rangeTip = key == QString::fromLatin1(Settings::keys::mainFadeRange)
                ? QObject::tr("Adjust the percentage of the available main guide range over which the Unlimited fade is drawn.")
                : QObject::tr("Adjust the percentage of the available hierarchy guide range over which the Unlimited fade is drawn.");
            row->setToolTip(rangeTip);
            caption->setToolTip(rangeTip);
            slider->setToolTip(rangeTip);
            value->setToolTip(rangeTip);
            styleSubordinateLabel(caption);
            styleSubordinateLabel(value);
            caption->setBuddy(slider);
            slider->setAccessibleName(caption->text());
            line->setContentsMargins(8, 3, 0, 0);
            line->setSpacing(5);
            slider->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            // Keep the native handle fully visible and clickable.
            slider->setFixedHeight(std::max(slider->minimumSizeHint().height(), slider->sizeHint().height() - 3));
            value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            value->setMinimumWidth(value->fontMetrics().horizontalAdvance(QStringLiteral("100%")));
            auto updateLabel = [value](int n) { value->setText(QString::number(n) + QStringLiteral("%")); };
            updateLabel(slider->value());
            line->addWidget(caption);
            line->addWidget(slider, 1);
            line->addWidget(value);
            form->addWidget(row);
            conditionalRows.push_back(row);
            form->addSpacing(10);
            auto updateVisibility = [row, combo, resizeTimer]() {
                row->setVisible(combo->currentData().toInt() == 5);
                resizeTimer->start(0);
            };
            updateVisibility();
            QObject::connect(combo, &QComboBox::currentIndexChanged, row, updateVisibility);
            QObject::connect(slider, &QSlider::sliderMoved, value, updateLabel);
            QObject::connect(slider, &QSlider::valueChanged, row, [organizer, key, updateLabel](int n) {
                updateLabel(n); organizer->setPluginSetting(Plugin::NAME, key, QVariant(n));
            });
            return row;
        };
        form = fadeColumn;
        auto* mainFadeCombo = addChoice(QObject::tr("Main Guide Fade Length"), QString::fromLatin1(Settings::keys::mainFadeLength), {QObject::tr("Unlimited"), QObject::tr("200 px"), QObject::tr("150 px"), QObject::tr("100 px"), QObject::tr("75 px"), QObject::tr("50 px"), QObject::tr("25 px"), QObject::tr("Off")}, QObject::tr("Choose how far the main separator guide fades. Unlimited uses the available range; Off disables the fade."), 1, 5, {5, 7, 6, 4, 3, 2, 1, 8}, true);
        auto* mainRangeRow = addFadeRange(mainFadeCombo, QString::fromLatin1(Settings::keys::mainFadeRange));
        auto* hierarchyFadeCombo = addChoice(QObject::tr("Hierarchy Fade Length"), QString::fromLatin1(Settings::keys::hierarchyFadeLength), {QObject::tr("Unlimited"), QObject::tr("200 px"), QObject::tr("150 px"), QObject::tr("100 px"), QObject::tr("75 px"), QObject::tr("50 px"), QObject::tr("25 px"), QObject::tr("Off")}, QObject::tr("Choose how far the hierarchy guide fades. Unlimited uses the available range; Off disables the fade."), 1, 5, {5, 7, 6, 4, 3, 2, 1, 8}, true);
        auto* hierarchyRangeRow = addFadeRange(hierarchyFadeCombo, QString::fromLatin1(Settings::keys::hierarchyFadeRange));
        auto* thicknessCombo = addChoice(QObject::tr("Guide thickness"), QString::fromLatin1(Settings::keys::guideThickness), {QObject::tr("2.00 px"), QObject::tr("1.50 px"), QObject::tr("1.25 px"), QObject::tr("1.00 px")}, QObject::tr("Adjust the thickness of the visual guide lines."), 1, 1, {4, 3, 2, 1});
        auto* indentRow = new QWidget(panel);
        auto* indentLayout = new QHBoxLayout(indentRow);
        indentLayout->setContentsMargins(8, 0, 0, 0);
        indentLayout->setSpacing(5);
        auto* indent = new FadeRangeSlider(surface, foreground, indentRow);
        indent->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        indent->setFixedHeight(std::max(indent->minimumSizeHint().height(), indent->sizeHint().height() - 3));
        indent->setRange(0, 24);
        indent->setTracking(false);
        const QString indentKey = QString::fromLatin1(Settings::keys::subIndentation);
        const auto indentStored = organizer->pluginSetting(Plugin::NAME, indentKey);
        indent->setValue(indentStored.isValid() ? std::clamp(indentStored.toInt(), 0, 24) : 12);
        auto* indentValue = new QLabel(QString::number(indent->value()) + QStringLiteral(" px"), indentRow);
        styleSubordinateLabel(indentValue);
        indentValue->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        indentValue->setMinimumWidth(indentValue->fontMetrics().horizontalAdvance(QStringLiteral("24 px")));
        indentLayout->addWidget(indent, 1);
        indentLayout->addWidget(indentValue);
        auto* indentCaption = new QLabel(QObject::tr("Sub-separator indentation"), panel);
        indentCaption->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        const auto indentTip = QObject::tr("Adjust the additional horizontal indentation of sub-separators, from 0 to 24 pixels.");
        indentCaption->setToolTip(indentTip);
        indentRow->setToolTip(indentTip);
        indent->setToolTip(indentTip);
        indentValue->setToolTip(indentTip);
        indentCaption->setBuddy(indent);
        indent->setAccessibleName(indentCaption->text());
        indentRow->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        form->addWidget(indentCaption);
        form->addSpacing(4);
        form->addWidget(indentRow);
        QObject::connect(indent, &QSlider::sliderMoved, indentValue, [indentValue](int value) {
            indentValue->setText(QString::number(value) + QStringLiteral(" px"));
        });
        QObject::connect(indent, &QSlider::valueChanged, indent, [organizer, indentKey, indentValue](int value) {
            indentValue->setText(QString::number(value) + QStringLiteral(" px"));
            organizer->setPluginSetting(Plugin::NAME, indentKey, QVariant(value));
        });
        const QColor inactive = QColor::fromRgbF(
            foreground.redF() * 0.42 + surface.redF() * 0.58,
            foreground.greenF() * 0.42 + surface.greenF() * 0.58,
            foreground.blueF() * 0.42 + surface.blueF() * 0.58);
        // The popup sets an explicit foreground for labels, so use an explicit
        // inactive color as well. All changes stay within this HUD.
        const auto updateAvailability = [=]() {
            const auto availability = quickGuideAvailability(guideModeCombo->currentData().toInt(), adjacentCombo->currentData().toInt());
            const auto setLabel = [=](QLabel* label, bool enabled, const QColor& activeColor) {
                label->setEnabled(enabled);
                label->setStyleSheet(QStringLiteral("color: %1; background: transparent;").arg((enabled ? activeColor : inactive).name()));
            };
            const auto setChoice = [&](QComboBox* combo, bool enabled) {
                combo->setEnabled(enabled);
                combo->setStyleSheet(enabled ? QString() : QStringLiteral("QComboBox:disabled { color: %1; }").arg(inactive.name()));
                setLabel(choiceCaptions.at(combo), enabled, foreground);
            };
            const auto setRow = [&](QWidget* row, bool enabled) {
                row->setEnabled(enabled);
                for (auto* label : row->findChildren<QLabel*>()) setLabel(label, enabled, muted);
                for (auto* combo : row->findChildren<QComboBox*>())
                    combo->setStyleSheet(enabled ? QString() : QStringLiteral("QComboBox:disabled { color: %1; }").arg(inactive.name()));
            };
            setChoice(guideShapeCombo, availability.hierarchy);
            setChoice(adjacentCombo, availability.adjacent);
            setChoice(mainFadeCombo, availability.hierarchy);
            setChoice(hierarchyFadeCombo, availability.hierarchy);
            setChoice(thicknessCombo, availability.anyGuides);
            setRow(adaptiveRow, availability.adaptive);
            setRow(mainRangeRow, availability.hierarchy && mainFadeCombo->currentData().toInt() == 5);
            setRow(hierarchyRangeRow, availability.hierarchy && hierarchyFadeCombo->currentData().toInt() == 5);
        };
        for (auto* combo : {guideModeCombo, adjacentCombo, mainFadeCombo, hierarchyFadeCombo})
            QObject::connect(combo, &QComboBox::currentIndexChanged, panel, updateAvailability);
        updateAvailability();
        const auto applyPreset = [panel, organizer, indent, indentValue, indentKey, reset, updateAvailability](int preset) {
            reset->setProperty("confirmReset", false);
            reset->setText(QStringLiteral("↺"));
            const auto values = quickPresetValues(preset);
            const std::map<QString, int> defaults = {
                {QString::fromLatin1(Settings::keys::dragDropBehavior), 1},
                {QString::fromLatin1(Settings::keys::detachmentOrdering), 1},
                {QString::fromLatin1(Settings::keys::separatorOwnership), values.ownership},
                {QString::fromLatin1(Settings::keys::directSeparatorNesting), values.directNesting},
                {QString::fromLatin1(Settings::keys::visualGuides), values.guideMode},
                {QString::fromLatin1(Settings::keys::mainIdentifier), values.identifier},
                {QString::fromLatin1(Settings::keys::guideTransition), 2},
                {QString::fromLatin1(Settings::keys::adjacentBoundary), 4},
                {QString::fromLatin1(Settings::keys::mainFadeLength), 5},
                {QString::fromLatin1(Settings::keys::adaptiveTransition), 1},
#if MO2_ESSENTIALS_EXPERIMENTAL_DRAG_COLOR
                {QString::fromLatin1(Settings::keys::dragColorTransition), 0},
#endif
                {QString::fromLatin1(Settings::keys::hierarchyFadeLength), 5},
                {QString::fromLatin1(Settings::keys::guideThickness), 1},
                {QString::fromLatin1(Settings::keys::mainFadeRange), 40},
                {QString::fromLatin1(Settings::keys::hierarchyFadeRange), 40},
                {indentKey, 12}
            };
            for (auto* combo : panel->findChildren<QComboBox*>()) {
                const auto key = combo->property("essentialsSettingKey").toString();
                const auto it = defaults.find(key);
                if (it == defaults.end()) continue;
                combo->setCurrentIndex(combo->findData(it->second));
            }
            for (auto* slider : panel->findChildren<QSlider*>())
                if (slider->property("essentialsFadeRangeKey").isValid()) slider->setValue(40);
            { const QSignalBlocker blocker(indent); indent->setValue(12); }
            indentValue->setText(QStringLiteral("12 px"));
            for (const auto& [key, value] : defaults)
                if (organizer->pluginSetting(Plugin::NAME, key) != QVariant(value))
                    organizer->setPluginSetting(Plugin::NAME, key, QVariant(value));
            updateAvailability();
            MO2_TRACE(QStringLiteral("HUD preset applied=%1").arg(preset));
        };
        QObject::connect(reset, &QToolButton::clicked, panel, [reset, applyPreset]() {
            if (!reset->property("confirmReset").toBool()) {
                reset->setProperty("confirmReset", true);
                reset->setText(QObject::tr("Confirm reset"));
                return;
            }
            applyPreset(0);
        });
        addDivider(outer);
        auto* presetRow = new QGridLayout;
        presetRow->setContentsMargins(0, 0, 0, 0);
        presetRow->setColumnStretch(0, 1);
        presetRow->setColumnStretch(1, 1);
        presetRow->setColumnStretch(2, 1);
        auto* vanillaPreset = new QPushButton(QObject::tr("Vanilla+"), panel);
        auto* essentialsPreset = new QPushButton(QObject::tr("MO2 Essentials"), panel);
        for (auto* presetButton : {vanillaPreset, essentialsPreset}) {
            presetButton->setFont(compactFont(presetButton->font()));
            presetButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            presetButton->setAutoDefault(false);
            presetButton->setDefault(false);
        }
        vanillaPreset->setToolTip(QObject::tr("Apply subtle hierarchy guides while preserving familiar separator movement. Custom shortcuts are kept."));
        essentialsPreset->setToolTip(QObject::tr("Apply the author's preferred visual guides and automatic adoption. Direct separator nesting remains disabled; custom shortcuts are kept."));
        auto* presetCaption = new QLabel(QObject::tr("Presets"), panel);
        styleSubordinateLabel(presetCaption);
        presetCaption->setAlignment(Qt::AlignCenter);
        // Equal side widths keep the label centered despite unequal button text.
        const int presetSideWidth = std::max(vanillaPreset->sizeHint().width(), essentialsPreset->sizeHint().width());
        presetRow->setColumnMinimumWidth(0, presetSideWidth);
        presetRow->setColumnMinimumWidth(2, presetSideWidth);
        presetRow->addWidget(vanillaPreset, 0, 0, Qt::AlignLeft);
        presetRow->addWidget(presetCaption, 0, 1, Qt::AlignHCenter);
        presetRow->addWidget(essentialsPreset, 0, 2, Qt::AlignRight);
        outer->addLayout(presetRow);
        QObject::connect(vanillaPreset, &QPushButton::clicked, panel, [applyPreset]() { applyPreset(1); });
        QObject::connect(essentialsPreset, &QPushButton::clicked, panel, [applyPreset]() { applyPreset(2); });
        action->setDefaultWidget(panel);
        popup->addAction(action);
        QObject::connect(popup, &QMenu::aboutToHide, button, [button, popup]() {
            // Some platform popup paths dismiss before delivering mousePressEvent.
            if (QGuiApplication::mouseButtons().testFlag(Qt::LeftButton) &&
                button->rect().contains(button->mapFromGlobal(QCursor::pos())))
                popup->setAttribute(Qt::WA_NoMouseReplay);
            button->setChecked(false);
            popup->deleteLater();
        });
        popup->ensurePolished();
        panel->ensurePolished();
        // Measure the fully populated layout without writing any setting or
        // changing a combo selection. Explicit visibility, not isVisible(), is
        // needed because the popup has not yet been shown.
        std::vector<bool> wasHidden;
        wasHidden.reserve(conditionalRows.size());
        for (auto* row : conditionalRows) {
            wasHidden.push_back(row->isHidden());
            row->show();
        }
        const auto invalidateLayout = [outer, sections, guideColumn, fadeColumn,
                                       placementColumn, orderingColumn, ownershipColumn, nestingColumn]() {
            for (auto* column : {guideColumn, fadeColumn, placementColumn, orderingColumn, ownershipColumn, nestingColumn})
                column->invalidate();
            sections->invalidate();
            outer->invalidate();
        };
        invalidateLayout();
        const int columnWidth = std::max({guideColumn->sizeHint().width(),
                                          fadeColumn->sizeHint().width(),
                                          placementColumn->sizeHint().width(),
                                          orderingColumn->sizeHint().width(),
                                          ownershipColumn->sizeHint().width(),
                                          nestingColumn->sizeHint().width()});
        sections->setColumnMinimumWidth(0, columnWidth);
        sections->setColumnMinimumWidth(1, columnWidth);
        invalidateLayout();
        const int panelWidth = std::max(outer->minimumSize().width(), outer->sizeHint().width());
        // Keep both column widths stable; measure height for the actual width
        // so wrapped labels (including translated text) are accounted for.
        const auto fitPanel = [panel, outer, panelWidth, invalidateLayout]() {
            invalidateLayout();
            const int preferredHeight = outer->hasHeightForWidth()
                ? outer->heightForWidth(panelWidth) : outer->sizeHint().height();
            const int height = std::max(outer->minimumSize().height(),
                                        preferredHeight >= 0 ? preferredHeight : outer->sizeHint().height());
            panel->setFixedSize(panelWidth, height);
            outer->activate();
            panel->updateGeometry();
        };
        fitPanel();
        action->changed();
        const QSize fullMenuHint = popup->sizeHint();
        const QSize chrome(std::max(0, fullMenuHint.width() - panel->width()),
                           std::max(0, fullMenuHint.height() - panel->height()));
        for (size_t i = 0; i < conditionalRows.size(); ++i)
            conditionalRows[i]->setVisible(!wasHidden[i]);
        const auto popupPosition = [button](const QSize& size) {
            QPoint point = button->mapToGlobal(QPoint(button->width() - size.width(), button->height() + 2));
            if (auto* screen = QGuiApplication::screenAt(button->mapToGlobal(button->rect().center()))) {
                const QRect area = screen->availableGeometry();
                point.setX(std::clamp(point.x(), area.left(), std::max(area.left(), area.right() - size.width() + 1)));
                if (point.y() + size.height() > area.bottom() + 1)
                    point.setY(button->mapToGlobal(QPoint(0, 0)).y() - size.height());
                point.setY(std::clamp(point.y(), area.top(), std::max(area.top(), area.bottom() - size.height() + 1)));
            }
            return point;
        };
        const auto fitPopup = [popup, panel, action, chrome, fitPanel, popupPosition]() {
            fitPanel();
            // Invalidate the menu's QWidgetAction rect before setting its size.
            // Never derive the next width from the current conditional state.
            action->changed();
            const QSize size = panel->size() + chrome;
            popup->setFixedSize(size);
            // Force QMenu to refresh its action layout even if the size is unchanged.
            (void)popup->sizeHint();
            if (popup->isVisible()) popup->move(popupPosition(size));
        };
        QObject::connect(resizeTimer, &QTimer::timeout, popup, [popup, fitPopup]() {
            if (popup->isVisible()) fitPopup();
        });
        // Apply the persisted visibility state before the very first popup.
        resizeTimer->stop();
        fitPopup();
        auto* hoverDescriptions = new QuickSettingsTooltips(popup, panel);
        popup->popup(popupPosition(popup->size()));
        hoverDescriptions->start();
        // Reconcile the native menu's first-show action geometry once polished.
        resizeTimer->start(0);
    });
}

class HistoryMenuButton final : public QPushButton {
public:
    HistoryMenuButton(const QString& text, QWidget* parent) : QPushButton(text, parent) {
        m_hoverTimer.setInterval(40);
        connect(&m_hoverTimer, &QTimer::timeout, this, [this]() { refreshHover(); });
    }
    QSize sizeHint() const override { return {fontMetrics().horizontalAdvance(text()) + 24, fontMetrics().height() + 6}; }
    QSize minimumSizeHint() const override { return sizeHint(); }
protected:
    void enterEvent(QEnterEvent* event) override { QPushButton::enterEvent(event); refreshHover(); }
    void leaveEvent(QEvent* event) override { QPushButton::leaveEvent(event); refreshHover(); }
    void showEvent(QShowEvent* event) override { QPushButton::showEvent(event); refreshHover(); m_hoverTimer.start(); }
    void hideEvent(QHideEvent* event) override { m_hoverTimer.stop(); m_hover = false; QPushButton::hideEvent(event); }
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        const bool selected = isEnabled() && m_hover;
        if (selected) painter.fillRect(rect(), palette().brush(QPalette::Midlight));
        style()->drawItemText(&painter, rect(), Qt::AlignCenter, palette(), isEnabled(), text(),
            QPalette::WindowText);
    }
private:
    void refreshHover() {
        const bool hovered = isVisible() && isEnabled() && rect().contains(mapFromGlobal(QCursor::pos()));
        if (hovered != m_hover) { m_hover = hovered; update(); }
    }
    QTimer m_hoverTimer;
    bool m_hover = false;
};
}


bool Plugin::init(MOBase::IOrganizer* organizer) {
    MO2_TRACE(QStringLiteral("SESSION revision=%1 mode=Diagnostic").arg(QStringLiteral(MO2_ESSENTIALS_REVISION)));
	if (!organizer || organizer->appVersion() != MOBase::VersionInfo{2, 5, 2})
		return false;
	// MO2 has registered the new name before init(). Import preferences
    // before reading activation state or installing any native hooks.
    if (!Settings::migratePluginIdentity(*organizer)) {
        MOBase::reportError(tr("MO2 Essentials could not migrate its plugin preferences. No organizational hooks were installed. Close MO2 and restore the backed-up instance preferences before retrying."));
        return false;
    }
    s_instance = this;
	s_dropPosition = {-1, 0};
	m_settings = &Settings::init(*organizer);
    organizer->onProfileChanged([this](auto*, auto*) {
        ++m_selectionEpoch;
        MO2_TRACE(QStringLiteral("PROFILE changed"));
        m_undo.clear();
        m_redo.clear();
        m_detachState = {};
        s_dropPosition = {-1, 0};
        QTimer::singleShot(0, this, [this]() {
            if (m_modListView && m_settings->pluginState()) {
                Utils::modListLayoutChanged(*m_modListView);
                m_modListView->viewport()->update();
            }
        });
    });

	if (m_settings->pluginState()) {
		installHook();
	}

	organizer->onUserInterfaceInitialized([this, organizer](auto* window) {
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
        m_settings->traceCurrentSettings();
#endif
        installQuickSettings(window, organizer);
		m_modListView = static_cast<ModListView*>(window->findChild<QTreeView*>("modList"));
		takeOverConnections();
		if (m_settings->pluginState()) {
			installUi();
		}

		m_settings->onSettingChanged([this](auto key, auto, auto) {
			if (m_settings->pluginState() && (key == Settings::keys::visualGuides || key == Settings::keys::guideColor ||
                key == Settings::keys::guideThickness || key == Settings::keys::mainFade ||
                key == Settings::keys::mainFadeLength || key == Settings::keys::mainIdentifier ||
                key == Settings::keys::subIndentation || key == Settings::keys::guideTransition ||
                key == Settings::keys::adjacentBoundary || key == Settings::keys::adaptiveTransition ||
                key == Settings::keys::mainFadeRange || key == Settings::keys::hierarchyFadeRange ||
                key == Settings::keys::hierarchyFadeLength || key == Settings::keys::dragColorTransition)) m_modListView->viewport()->update();

		});
	});

	m_settings->onPluginStateChanged([this](auto state) {
		if (state) {
			installHook();
			installUi();
			Utils::modListLayoutChanged(*m_modListView);
		} else {
			uninstall();
			Utils::modListLayoutChanged(*m_modListView);
		}
	});

	return true;
}

QString Plugin::name() const { return NAME; }

QString Plugin::author() const { return "goldghoti"; }

QString Plugin::description() const { return tr("Extend Mod Organizer 2 with sub-separators, group organization, Undo/Redo, customizable hierarchy guides and Quick Settings."); }

MOBase::VersionInfo Plugin::version() const { return {0, 4, 4}; }

QList<MOBase::PluginSetting> Plugin::settings() const { return Settings::pluginSetting(); }

void Plugin::installHook() {
	using Utils::void_cast;
	const std::vector<std::pair<ptrdiff_t, void*>> targets{
		{offsets::ModListView::refreshExpandedItems, void_cast(&Override::ModListView::refreshExpandedItems)},
		{offsets::ModListView::refreshMarkersAndPlugins, void_cast(&Override::ModListView::refreshMarkersAndPlugins)},
		{offsets::ModListView::visualRect, void_cast(&Override::ModListView::visualRect_)},
		{offsets::ModListView::drawBranches, void_cast(&Override::ModListView::drawBranches_)},
		{offsets::ModListView::markerColor, void_cast(&Override::ModListView::markerColor)},
		{offsets::ModListView::modFlags, void_cast(&Override::ModListView::modFlags)},
		{offsets::ModListView::conflictFlags, void_cast(&Override::ModListView::conflictFlags)},
		{offsets::ModListView::contents, void_cast(&Override::ModListView::contents)},
		{offsets::ModListView::mousePressEvent, void_cast(&Override::ModListView::mouseEvent)},
		{offsets::ModListView::mouseReleseEvent, void_cast(&Override::ModListView::mouseEvent)},
		{offsets::ModListView::onExternalFolderDropped, void_cast(&Override::ModListView::onExternalFolderDropped)},
		{offsets::ModListByPriorityProxy::buildTree, void_cast(&Override::ModListByPriorityProxy::buildTree)},
		{offsets::ModListByPriorityProxy::canDropMimeData,
			void_cast(&Override::ModListByPriorityProxy::canDropMimeData_)},
		{offsets::ModListByPriorityProxy::dropMimeData, void_cast(&Override::ModListByPriorityProxy::dropMimeData_)},
		{offsets::ModListStyledItemDelegate::paint, void_cast(&Override::ModListStyledItemDelegate::paint_)},
		{offsets::ModListViewActions::installMod, void_cast(&Override::ModListViewActions::installMod)},
		{offsets::ModListViewActions::createEmptyMod, void_cast(&Override::ModListViewActions::createEmptyMod)},
		{offsets::ModListViewActions::createSeparator, void_cast(&Override::ModListViewActions::createSeparator)},
	};

	const auto base = Utils::base();
	for (const auto [offset, dst] : targets) {
		auto src = (void*)(base + offset);
		if (!Utils::Injector::data().contains(src)) {
			Utils::Injector::installJmp(src, dst);
		}
	}
}

void Plugin::installUi() {
    migrateExistingProfiles();
	m_modListView->installEventFilter(this);
    m_modListView->viewport()->installEventFilter(this);
	m_modListView->setIndentation(0);
	m_modListView->m_byPriorityProxy->m_dropPosition = static_cast<ModListView::DropPosition>(INT_MAX);

	auto connection = connect(m_modListView->m_core->modList(), &QAbstractItemModel::rowsAboutToBeRemoved, this,
		&Plugin::onModRemoved, Qt::UniqueConnection);
	if (connection)
		m_connections.push_back(std::move(connection));
}

void Plugin::uninstall() {
    ++m_selectionEpoch;
	for (const auto [src, old] : Utils::Injector::data()) {
		Utils::Injector::uninstall(src);
	}
	for (auto connection : m_connections) {
		QObject::disconnect(connection);
	}
	m_modListView->removeEventFilter(this);
    m_modListView->viewport()->removeEventFilter(this);
    s_previewDrag = false;
    setPreviewOwners({});
	m_modListView->resetIndentation();
	m_modListView->m_byPriorityProxy->m_dropPosition = ModListView::OnItem;
}

void Plugin::onModRemoved(const QModelIndex&, int row, int) {
	if (m_modListView->hasCollapsibleSeparators() && m_modListView->m_byPriorityProxy->m_IndexToItem.contains(row)) {
		auto item = m_modListView->m_byPriorityProxy->m_IndexToItem[row].get();
		auto size = -1;
		if (item->mod->isSeparator()) {
			size += item->children.size();
		}
		auto parent = item->parent;
		if (parent && parent->parent) {
			if (auto maxSize = getMaxSize(parent->mod); 0 < maxSize) {
				setMaxSize(parent->mod, maxSize + size);
			}
			if (auto childIndex = parent->childIndex(item);
				0 < childIndex && parent->children[childIndex - 1]->mod->isSeparator()) {
				setMaxSize(parent->children[childIndex - 1]->mod, parent->children[childIndex - 1]->children.size());
			}
		}
	}
}

void Plugin::takeOverConnections() {
	auto modList = m_modListView->m_core->modList();

	modList->disconnect(SIGNAL(downloadArchiveDropped(int, int)), m_modListView, nullptr);
	connect(modList, SIGNAL(downloadArchiveDropped(int, int)), SLOT(onDownloadDropped(int, int)),
		static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));
	modList->disconnect(SIGNAL(externalArchiveDropped(const QUrl&, int)), m_modListView, nullptr);
	connect(modList, SIGNAL(externalArchiveDropped(const QUrl&, int)), SLOT(onExternalDropped(const QUrl&, int)),
		static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::UniqueConnection));
}

void Plugin::onDownloadDropped(int row, int priority) {
	if (!(m_settings->pluginState() && m_modListView->hasCollapsibleSeparators() &&
			m_modListView->sortOrder() == Qt::AscendingOrder)) {
		m_modListView->m_core->installDownload(row, priority);
		return;
	}
	Utils::lockAbovePosition(*m_modListView->m_byPriorityProxy, s_dropPosition.first, s_dropPosition.second);
	QString parentName = 0 <= s_dropPosition.first ? ModInfo::getByIndex(s_dropPosition.first)->name() : "";
	auto numMods = ModInfo::getNumMods();

	auto modInfo = m_modListView->m_core->installDownload(row, priority);

	if (modInfo && !parentName.isEmpty() && numMods != ModInfo::getNumMods()) {
		auto parentModInfo = ModInfo::getByName(parentName);
		if (parentModInfo->isSeparator()) {
			if (auto maxSize = getMaxSize(parentModInfo); 0 <= maxSize) {
				setMaxSize(parentModInfo, maxSize + 1);
				Utils::modListLayoutChanged(*m_modListView);
			}
		}
	}
}

void Plugin::onExternalDropped(const QUrl& url, int priority) {
	if (!(m_settings->pluginState() && m_modListView->hasCollapsibleSeparators() &&
			m_modListView->sortOrder() == Qt::AscendingOrder)) {
		m_modListView->setWindowState(Qt::WindowActive);
		m_modListView->m_core->installArchive(url.toLocalFile(), priority, false, nullptr);
		return;
	}
	Utils::lockAbovePosition(*m_modListView->m_byPriorityProxy, s_dropPosition.first, s_dropPosition.second);
	QString parentName = 0 <= s_dropPosition.first ? ModInfo::getByIndex(s_dropPosition.first)->name() : "";
	auto numMods = ModInfo::getNumMods();

	m_modListView->setWindowState(Qt::WindowActive);
	auto modInfo = m_modListView->m_core->installArchive(url.toLocalFile(), priority, false, nullptr);

	if (modInfo && !parentName.isEmpty() && numMods != ModInfo::getNumMods()) {
		auto parentModInfo = ModInfo::getByName(parentName);
		if (parentModInfo->isSeparator()) {
			if (auto maxSize = getMaxSize(parentModInfo); 0 <= maxSize) {
				setMaxSize(parentModInfo, maxSize + 1);
				Utils::modListLayoutChanged(*m_modListView);
			}
		}
	}
}

std::vector<int> Plugin::selectedModIndexes() const {
    std::vector<int> indexes;
    if (!m_modListView || !m_modListView->selectionModel()) return indexes;
    const auto rows = m_modListView->selectionModel()->selectedRows();
    for (const auto& row : rows) {
        const auto value = row.data(ModList::IndexRole);
        if (value.isValid()) indexes.push_back(value.toInt());
    }
    std::sort(indexes.begin(), indexes.end());
    indexes.erase(std::unique(indexes.begin(), indexes.end()), indexes.end());
    return indexes;
}

// A selection of nested headers takes precedence over their selected children.
// -1: mods only; -2: ambiguous/unsupported selection; otherwise first header.
int Plugin::selectedDetachSeparator(std::vector<int>* headers) const {
    const auto indexes = selectedModIndexes();
    std::vector<int> selected;
    for (int id : indexes) {
        const auto mod = ModInfo::getByIndex(id);
        if (!mod || !mod->isSeparator()) continue;
        if (getNest(mod) != 1) return -2;
        selected.push_back(id);
    }
    if (selected.empty()) return -1;
    if (!m_modListView->hasCollapsibleSeparators()) return -2;
    auto* proxy = m_modListView->m_byPriorityProxy;
    const std::set<int> headerSet(selected.begin(), selected.end());
    for (int id : selected) {
        if (!proxy->m_IndexToItem.contains(id)) return -2;
        const auto* item = proxy->m_IndexToItem.at(id).get();
        if (!item->parent || !item->parent->mod || !item->parent->mod->isSeparator() ||
            getNest(item->parent->mod) != 0) return -2;
    }
    for (int id : indexes) {
        if (headerSet.contains(id)) continue;
        if (!proxy->m_IndexToItem.contains(id)) return -2;
        const auto* item = proxy->m_IndexToItem.at(id).get();
        if (!item->parent || !headerSet.contains(static_cast<int>(item->parent->index)) ||
            !item->mod || item->mod->isSeparator() || item->mod->isBackup() || item->mod->isOverwrite()) return -2;
    }
    if (headers) *headers = selected;
    return selected.front();
}

// Resolve a normal separator group without treating its selected mods as
// independent attachment requests. -1 means mods only; -2 means invalid.
int Plugin::selectedNestSeparator(std::vector<int>* headers) const {
    const auto indexes = selectedModIndexes();
    std::vector<int> selectedHeaders;
    bool allMain = true;
    for (int id : indexes) {
        const auto mod = ModInfo::getByIndex(id);
        if (!mod || !mod->isSeparator()) continue;
        selectedHeaders.push_back(id);
        if (getNest(mod) != 0) allMain = false;
    }
    if (headers) *headers = selectedHeaders;
    if (selectedHeaders.empty()) return -1;
    if (!allMain) return -2;
    const int header = selectedHeaders.front();
    if (selectedHeaders.size() > 1) {
        const auto layout = captureMovementLayout(true);
        return layout && MovementPlan::nestBatch(*layout, indexes) ? header : -2;
    }
    if (!m_modListView->hasCollapsibleSeparators()) return -2;
    auto* proxy = m_modListView->m_byPriorityProxy;
    if (!proxy->m_IndexToItem.contains(header)) return -2;
    const auto* item = proxy->m_IndexToItem.at(header).get();
    if (item->parent != &proxy->m_Root) return -2;
    for (const auto* child : item->children)
        if (child->mod && child->mod->isSeparator()) return -2;
    for (int id : indexes) {
        if (id == header) continue;
        if (!proxy->m_IndexToItem.contains(id) ||
            proxy->m_IndexToItem.at(id)->parent != item) return -2;
    }
    for (const auto* sibling : proxy->m_Root.children) {
        if (sibling == item) break;
        if (sibling->mod && sibling->mod->isSeparator()) return header;
    }
    return -2;
}

// Plan against the original tree, not the changing selection or intermediate
// ownership. Each group has a fixed original owner and ordered mod IDs.
bool Plugin::batchNormalMods(bool adding, bool execute) {
    if (!m_modListView || !m_modListView->hasCollapsibleSeparators() ||
        m_modListView->sortOrder() != Qt::AscendingOrder ||
        m_modListView->sortColumn() != ModList::COL_PRIORITY) return false;
    if (!adding) return detachNormalMods(selectedModIndexes(), execute);
    auto* core = m_modListView->m_core;
    auto profile = core->currentProfile();
    if (!profile) return false;
    auto* proxy = m_modListView->m_byPriorityProxy;
    struct Group { int owner; int anchor; int originalSize; std::vector<int> mods; };
    std::map<int, Group> groups;
    auto indexes = selectedModIndexes();
    std::sort(indexes.begin(), indexes.end(), [&](int a, int b) {
        return profile->getModPriority(a) < profile->getModPriority(b);
    });
    for (int index : indexes) {
        if (!proxy->m_IndexToItem.contains(index)) continue;
        const auto* item = proxy->m_IndexToItem.at(index).get();
        if (!item->mod || item->mod->isSeparator() || item->mod->isBackup() || item->mod->isOverwrite()) continue;
        const auto* parent = item->parent;
        if (!parent || parent == &proxy->m_Root || !parent->mod || !parent->mod->isSeparator()) continue;
        const auto* owner = parent;
        if (adding) {
            if (getNest(parent->mod) != 0) continue;
            owner = nullptr;
            for (const auto* sibling : parent->children) {
                if (sibling == item) break;
                if (sibling->mod && sibling->mod->isSeparator()) owner = sibling;
            }
            if (!owner) continue;
        } else if (getNest(parent->mod) != 1) continue;
        if (!adding && owner->children.empty()) continue;
        const int anchor = owner->children.empty() ? owner->index : owner->children.back()->index;
        auto [it, inserted] = groups.try_emplace(profile->getModPriority(owner->index),
            Group{static_cast<int>(owner->index), anchor, static_cast<int>(owner->children.size()), {}});
        (void)inserted;
        it->second.mods.push_back(index);
    }
    if (groups.empty()) return false;
    if (!execute) return true;
    MO2_TRACE_SCOPE("batchNormalMods execute");
    MO2_TRACE(QStringLiteral("adding=%1 selected=%2").arg(adding ? 1 : 0).arg(Diagnostic::positions(profile, indexes)));
    // No tree pointers survive a priority change. Use stable IDs and current
    // priorities. Keep explicit limits so intervening mods cannot be adopted.
    for (auto& entry : groups) {
        auto& group = entry.second;
        const auto owner = ModInfo::getByIndex(group.owner);
        setMaxSize(owner, group.originalSize);
        if (adding) {
            int anchor = group.anchor;
            // Skip the prefix already adjacent to the owner. The old loop is
            // retained for single moves, unsupported layouts and failed checks.
            auto first = group.mods.begin();
            int nextPriority = profile->getModPriority(anchor) + 1;
            while (first != group.mods.end() && profile->getModPriority(*first) == nextPriority) {
                ++first;
                ++nextPriority;
            }
            bool batched = false;
            if (group.mods.end() - first >= 2) {
                for (const auto& [priority, id] : profile->getAllIndexesByPriority()) {
                    if (static_cast<int>(priority) != nextPriority) continue;
                    const std::vector<int> moving(first, group.mods.end());
                    batched = tryVerifiedUpwardBatch(proxy->sourceModel(), profile, moving, static_cast<int>(id));
                    break;
                }
            }
            MO2_TRACE(QStringLiteral("attachment native verified=%1").arg(batched ? 1 : 0));
            (void)batched;
            // Run the established loop even after a successful batch; it is a
            // no-op for correctly placed mods and retains the old fallback.
            for (int index : group.mods) {
                const int destination = profile->getModPriority(anchor) + 1;
                if (profile->getModPriority(index) != destination)
                    MO2_TRACE_MOVE(profile, core->modList()->changeModPriority(index, destination), index, destination);
                anchor = index;
            }
            setMaxSize(owner, group.originalSize + static_cast<int>(group.mods.size()));
        } else {
            const int destination = profile->getModPriority(group.anchor);
            for (int index : group.mods) {
                if (profile->getModPriority(index) != destination)
                    MO2_TRACE_MOVE(profile, core->modList()->changeModPriority(index, destination), index, destination);
            }
            setMaxSize(owner, group.originalSize - static_cast<int>(group.mods.size()));
        }
    }
    Utils::modListLayoutChanged(*m_modListView);
    return true;
}

// Plan each ownership range once. Keep a session-local ordering baseline for
// successive detaches; snapshots invalidate it after unrelated priority changes.
bool Plugin::detachNormalMods(const std::vector<int>& indexes, bool execute) {
    if (!m_modListView || !m_modListView->hasCollapsibleSeparators()) return false;
    auto* core = m_modListView->m_core;
    auto profile = core->currentProfile();
    if (!profile) return false;
    auto* proxy = m_modListView->m_byPriorityProxy;
    struct Group { std::vector<int> owned, selected; };
    std::map<int, Group> groups;
    struct Placement { int firstSub = -1; int lastSub = -1; std::vector<int> mods, original; };
    std::map<int, Placement> placements;
    std::map<int, int> limits;
    for (int index : indexes) {
        if (!proxy->m_IndexToItem.contains(index)) continue;
        const auto* item = proxy->m_IndexToItem.at(index).get();
        if (!item->mod || item->mod->isSeparator() || item->mod->isBackup() || item->mod->isOverwrite()) continue;
        const auto* parent = item->parent;
        if (!parent || parent == &proxy->m_Root || !parent->mod ||
            !parent->mod->isSeparator() || getNest(parent->mod) != 1) continue;
        if (!execute) return true;
        auto& group = groups[static_cast<int>(parent->index)];
        if (group.owned.empty()) {
            for (const auto* child : parent->children)
                group.owned.push_back(static_cast<int>(child->index));
        }
        group.selected.push_back(index);
        const auto* main = parent->parent;
        if (main && main != &proxy->m_Root) {
            auto& placement = placements[static_cast<int>(main->index)];
            placement.mods.push_back(index);
            if (placement.firstSub < 0) {
                for (const auto* sibling : main->children) {
                    if (!sibling->mod || !sibling->mod->isSeparator()) continue;
                    const int id = static_cast<int>(sibling->index);
                    if (placement.firstSub < 0) placement.firstSub = id;
                    placement.lastSub = id;
                    limits[id] = static_cast<int>(sibling->children.size());
                    for (const auto* child : sibling->children)
                        placement.original.push_back(static_cast<int>(child->index));
                }
            }
        }
    }
    if (groups.empty()) return false;
    MO2_TRACE_SCOPE("detachNormalMods execute");
    MO2_TRACE(QStringLiteral("selected=%1").arg(Diagnostic::positions(profile, indexes)));
    // Keep native model signals enabled; only defer painting for batch moves.
    struct PaintGuard {
        QWidget* widget;
        bool restore;
        ~PaintGuard() { if (restore) widget->setUpdatesEnabled(true); }
    } paintGuard{m_modListView, indexes.size() > 1 && m_modListView->updatesEnabled()};
    if (paintGuard.restore) paintGuard.widget->setUpdatesEnabled(false);
    auto orders = snapshot().detachOrders;
    const bool above = m_settings->dragDropBehavior() == 0;
    const int ordering = m_settings->detachmentOrdering();
    MO2_TRACE(QStringLiteral("placement_above=%1 ordering=%2 limits=%3").arg(above ? 1 : 0).arg(ordering).arg(Diagnostic::pairs(limits)));
    for (const auto& [id, size] : limits) {
        const auto mod = ModInfo::getByIndex(id);
        if (getMaxSize(mod) != size) setMaxSize(mod, size);
    }
    for (auto& [id, placement] : placements) {
        auto& history = orders[id];
        // History belongs to the destination main separator, not the source child.
        // A placement change starts a new ordering session.
        if (history.original.empty() || history.placement != (above ? 0 : 1) || history.ordering != ordering) {
            history = {placement.original, {}, above ? 0 : 1, ordering};
            std::sort(history.original.begin(), history.original.end(), [&](int a, int b) {
                return profile->getModPriority(a) < profile->getModPriority(b);
            });
        }
        std::unordered_set<int> moving(history.detached.begin(), history.detached.end());
        if (ordering == 1) {
            // Append each new selection in its current relative priority order.
            std::sort(placement.mods.begin(), placement.mods.end(), [&](int a, int b) {
                return profile->getModPriority(a) < profile->getModPriority(b);
            });
            auto sequence = history.detached;
            for (int index : placement.mods)
                if (moving.insert(index).second) sequence.push_back(index);
            placement.mods = std::move(sequence);
        } else {
            moving.insert(placement.mods.begin(), placement.mods.end());
            placement.mods.clear();
            for (int index : history.original)
                if (moving.contains(index)) placement.mods.push_back(index);
        }
        history.detached = placement.mods;
    }
    for (const auto& [ownerIndex, group] : groups) {
        MO2_TRACE_SCOPE("detach local owner phase");
        MO2_TRACE(QStringLiteral("owner=%1 owned=%2 selected=%3").arg(ownerIndex).arg(Diagnostic::positions(profile, group.owned)).arg(Diagnostic::positions(profile, group.selected)));
        DetachOrder order{group.owned, {}};
        const int start = profile->getModPriority(ownerIndex) + 1;
        const bool hadTail = !order.detached.empty();
        std::vector<int> remaining, detached;
        const std::unordered_set<int> selectedSet(group.selected.begin(), group.selected.end());
        const std::unordered_set<int> tailSet(order.detached.begin(), order.detached.end());
        for (int index : group.owned) {
            if (!selectedSet.contains(index))
                remaining.push_back(index);
        }
        for (int index : order.original) {
            if (selectedSet.contains(index) || tailSet.contains(index))
                detached.push_back(index);
        }
        const auto owner = ModInfo::getByIndex(ownerIndex);
        // Lock ownership during native priority updates, then shrink once.
        if (getMaxSize(owner) != static_cast<int>(group.owned.size()))
            setMaxSize(owner, static_cast<int>(group.owned.size()));
        if (indexes.size() > 1) {
            // Keep a longest already-ordered subsequence in place. Every other
            // item can be relocated once, directly before its final successor.
            std::vector<int> desired = remaining;
            desired.insert(desired.end(), detached.begin(), detached.end());
            // For a fresh detached tail, native drag/drop can consolidate
            // model notifications for a whole group. Avoid moving a larger
            // selection than the retained block; verify the result below.
            if (!hadTail && !remaining.empty() && detached.size() <= remaining.size()) {
                bool needsMove = false;
                for (size_t i = 0; i < desired.size(); ++i)
                    if (profile->getModPriority(desired[i]) != start + static_cast<int>(i))
                        needsMove = true;
                if (needsMove) {
                    const int end = start + static_cast<int>(desired.size());
                    for (const auto& [priority, id] : profile->getAllIndexesByPriority()) {
                        if (priority != end) continue;
                        const auto mod = ModInfo::getByIndex(id);
                        if (mod && !mod->isBackup() && !mod->isOverwrite())
                            tryNativeBatch(proxy->sourceModel(), profile, detached, static_cast<int>(id), true);
                        break;
                    }
                }
            } else if (!hadTail && detached.size() > remaining.size()) {
                const bool retainedBatch = tryDetachRetainedBatch(proxy->sourceModel(), profile,
                                                                  remaining, detached, start);
                MO2_TRACE(QStringLiteral("local retained batch verified=%1").arg(retainedBatch ? 1 : 0));
                (void)retainedBatch;
            }
            // The LIS fallback also verifies/repairs the native drop result.
            std::vector<int> tails, ends;
            std::vector<int> previous(desired.size(), -1);
            std::vector<bool> keep(desired.size(), false);
            for (int i = 0; i < static_cast<int>(desired.size()); ++i) {
                const int priority = profile->getModPriority(desired[i]);
                auto it = std::lower_bound(tails.begin(), tails.end(), priority);
                const auto slot = static_cast<size_t>(it - tails.begin());
                if (slot > 0) previous[i] = ends[slot - 1];
                if (it == tails.end()) {
                    tails.push_back(priority);
                    ends.push_back(i);
                } else {
                    *it = priority;
                    ends[slot] = i;
                }
            }
            if (!ends.empty()) {
                for (int i = ends.back(); i >= 0; i = previous[i]) keep[i] = true;
            }
            for (int i = static_cast<int>(desired.size()) - 1; i >= 0; --i) {
                if (keep[i]) continue;
                const int oldPriority = profile->getModPriority(desired[i]);
                int target = start + static_cast<int>(desired.size()) - 1;
                if (i + 1 < static_cast<int>(desired.size())) {
                    target = profile->getModPriority(desired[i + 1]);
                    if (oldPriority < target) --target;
                }
                if (oldPriority != target)
                    MO2_TRACE_MOVE(profile, core->modList()->changeModPriority(desired[i], target), desired[i], target);
            }
        } else if (!hadTail && remaining.size() < detached.size()) {
            // Moving the smaller retained prefix avoids rotating a large
            // detached selection. Detaching everything needs zero moves.
            for (size_t i = 0; i < remaining.size(); ++i) {
                const int target = start + static_cast<int>(i);
                if (profile->getModPriority(remaining[i]) != target)
                    MO2_TRACE_MOVE(profile, core->modList()->changeModPriority(remaining[i], target), remaining[i], target);
            }
        } else {
            // Place the desired tail from right to left, never disturbing
            // a suffix that is already correct.
            for (size_t i = detached.size(); i > 0; --i) {
                const int target = start + static_cast<int>(remaining.size() + i - 1);
                if (profile->getModPriority(detached[i - 1]) != target)
                    MO2_TRACE_MOVE(profile, core->modList()->changeModPriority(detached[i - 1], target), detached[i - 1], target);
            }
        }
        MO2_TRACE(QStringLiteral("local retained=%1 detached=%2").arg(Diagnostic::positions(profile, remaining)).arg(Diagnostic::positions(profile, detached)));
        setMaxSize(owner, static_cast<int>(remaining.size()));
    }
    // Relocate only the detached mods, leaving all sibling ownership limits locked.
    // The local ordering algorithm above remains intact.
    for (const auto& [mainId, placement] : placements) {
        (void)mainId;
        if (placement.firstSub < 0 || placement.lastSub < 0) continue;
        int anchor = placement.firstSub;
        if (!above) {
            const int boundary = profile->getModPriority(placement.lastSub) + 1 +
                getMaxSize(ModInfo::getByIndex(placement.lastSub));
            anchor = -1;
            const std::unordered_set<int> moving(placement.mods.begin(), placement.mods.end());
            for (const auto& [priority, id] : profile->getAllIndexesByPriority()) {
                if (priority < boundary || moving.contains(static_cast<int>(id))) continue;
                anchor = static_cast<int>(id);
                break;
            }
        }
        MO2_TRACE_SCOPE("detach destination phase");
        MO2_TRACE(QStringLiteral("main=%1 first=%2 last=%3 anchor=%4 moving=%5").arg(mainId).arg(placement.firstSub).arg(placement.lastSub).arg(anchor).arg(Diagnostic::positions(profile, placement.mods)));
        // Move in original priority order immediately before the fixed anchor.
        // Skip a block already in the desired position.
        bool positioned = anchor >= 0;
        if (positioned) {
            const int startAt = profile->getModPriority(anchor) - static_cast<int>(placement.mods.size());
            for (size_t i = 0; i < placement.mods.size(); ++i)
                if (profile->getModPriority(placement.mods[i]) != startAt + static_cast<int>(i)) positioned = false;
        }
        if (!positioned) {
            if (anchor >= 0) {
                if (!tryDetachRotation(proxy->sourceModel(), profile, placement.mods, anchor)) {
                    const bool attempted = tryNativeBatch(proxy->sourceModel(), profile, placement.mods, anchor, !above);
                    // A native batch may create the exact contiguous rotation
                    // that was not yet eligible before the drop. Retry once.
                    if (attempted) {
                        const bool rotated = tryDetachRotation(proxy->sourceModel(), profile, placement.mods, anchor);
                        MO2_TRACE(QStringLiteral("post-drop rotation verified=%1").arg(rotated ? 1 : 0));
                        (void)rotated;
                    }
                }
                const int startAt = profile->getModPriority(anchor) - static_cast<int>(placement.mods.size());
                bool verified = true;
                for (size_t i = 0; i < placement.mods.size(); ++i)
                    if (profile->getModPriority(placement.mods[i]) != startAt + static_cast<int>(i)) verified = false;
                MO2_TRACE(QStringLiteral("native placement verified=%1").arg(verified ? 1 : 0));
                if (verified) continue;
            }
            MO2_TRACE(QStringLiteral("destination individual fallback"));
            for (int id : placement.mods) {
                const int old = profile->getModPriority(id);
                int target = old;
                if (anchor >= 0) {
                    target = profile->getModPriority(anchor);
                    if (old < target) --target;
                } else {
                    for (const auto& [priority, other] : profile->getAllIndexesByPriority()) {
                        const auto mod = ModInfo::getByIndex(other);
                        if (mod && !mod->isOverwrite() && !mod->isBackup()) target = std::max(target, static_cast<int>(priority));
                    }
                }
                if (old != target) MO2_TRACE_MOVE(profile, core->modList()->changeModPriority(id, target), id, target);
            }
        }
    }
    // Keep the destination history only when the detached block is contiguous
    // and still in its intended original order.
    for (const auto& [mainId, placement] : placements) {
        auto it = orders.find(mainId);
        if (it == orders.end() || placement.mods.empty()) continue;
        const int startAt = profile->getModPriority(placement.mods.front());
        bool valid = startAt >= 0;
        for (size_t i = 0; i < placement.mods.size(); ++i)
            if (profile->getModPriority(placement.mods[i]) != startAt + static_cast<int>(i)) valid = false;
        MO2_TRACE(QStringLiteral("placement contiguous=%1 main=%2 actual=%3").arg(valid ? 1 : 0).arg(mainId).arg(Diagnostic::positions(profile, placement.mods)));
        if (!valid) orders.erase(it);
    }
    Utils::modListLayoutChanged(*m_modListView);
    m_detachState = snapshot();
    m_detachState.detachOrders = std::move(orders);
    return true;
}

bool Plugin::nestSelectedUnderPrevious() {
    MO2_TRACE_SCOPE("nestSelectedUnderPrevious");
	if (!m_modListView || !m_modListView->m_core->currentProfile() ||
		m_modListView->sortOrder() != Qt::AscendingOrder ||
		m_modListView->sortColumn() != ModList::COL_PRIORITY)
		return false;
    const auto indexes = selectedModIndexes();
    std::vector<int> headers;
    const int header = selectedNestSeparator(&headers);
    if (header == -2 || indexes.empty()) return false;
    if (headers.size() > 1) return nestSelectedBatch(indexes);
    if (header < 0 && indexes.size() > 1) return batchNormalMods(true, true);
    const int selectedIndex = header >= 0 ? header : indexes.front();
	auto mod = ModInfo::getByIndex(selectedIndex);
	if (!mod || mod->isBackup() || mod->isOverwrite()) return false;
	auto profile = m_modListView->m_core->currentProfile();
    if (!mod->isSeparator()) {
        auto* proxy = m_modListView->m_byPriorityProxy;
        if (!m_modListView->hasCollapsibleSeparators()) return false;
        auto* item = proxy->m_IndexToItem.at(selectedIndex).get();
        auto* parent = item->parent;
        if (!parent || parent == &proxy->m_Root || !parent->mod ||
            !parent->mod->isSeparator() || getNest(parent->mod) != 0) return false;
        // Find the preceding sub-separator within this main separator.
        // Never cross another main separator or absorb intervening mods.
        int targetIndex = -1;
        int lastIndex = -1;
        int ownedModCount = 0;
        for (auto* sibling : parent->children) {
            if (sibling == item) break;
            if (sibling->mod && sibling->mod->isSeparator()) {
                targetIndex = sibling->index;
                ownedModCount = static_cast<int>(sibling->children.size());
                lastIndex = ownedModCount ? sibling->children.back()->index : targetIndex;
            }
        }
        if (targetIndex < 0) return false;
        const auto target = ModInfo::getByIndex(targetIndex);
        const int destination = profile->getModPriority(lastIndex) + 1;
        // Lock the old boundary during the move, then extend by exactly one.
        setMaxSize(target, ownedModCount);
        if (profile->getModPriority(selectedIndex) != destination)
            MO2_TRACE_MOVE(profile, m_modListView->m_core->modList()->changeModPriority(selectedIndex, destination), selectedIndex, destination);
        setMaxSize(target, ownedModCount + 1);
        Utils::modListLayoutChanged(*m_modListView);
        return true;
    }
	if (getNest(mod) != 0) return false;
    if (m_modListView->hasCollapsibleSeparators()) {
        auto* proxy = m_modListView->m_byPriorityProxy;
        if (!proxy->m_IndexToItem.contains(selectedIndex)) return false;
        const auto* item = proxy->m_IndexToItem.at(selectedIndex).get();
        if (std::any_of(item->children.begin(), item->children.end(),
            [](const auto* entry) { return entry->mod && entry->mod->isSeparator(); })) return false;
        if (item->parent != &proxy->m_Root) return false;
        bool precedingParent = false;
        for (const auto* sibling : proxy->m_Root.children) {
            if (sibling == item) break;
            if (sibling->mod && sibling->mod->isSeparator()) precedingParent = true;
        }
        if (!precedingParent) return false;
    }
	const int priority = profile->getModPriority(selectedIndex);
	int candidate = -1;
	int candidatePriority = -1;
	for (const auto& [p, index] : profile->getAllIndexesByPriority()) {
		if (p >= priority) break;
		auto other = ModInfo::getByIndex(index);
		if (other && other->isSeparator() && getNest(other) == 0 && p > candidatePriority) {
			candidate = index;
			candidatePriority = p;
		}
	}
	if (candidate < 0) return false;
	setMaxSize(mod, -1);
	setNest(mod, 1); // One level only: normal separator -> sub-separator.
	Utils::modListLayoutChanged(*m_modListView);
	return true;
}

// Batch nesting changes only depth/size metadata. The shared commit gate
// verifies exact priorities, ownership and recovery before history is recorded.
bool Plugin::nestSelectedBatch(const std::vector<int>& indexes) {
    MO2_TRACE_SCOPE("nestSelectedBatch");
    if (!m_settings || !m_settings->pluginState() || !m_modListView ||
        !m_modListView->selectionModel() ||
        static_cast<std::size_t>(m_modListView->selectionModel()->selectedRows().size()) != indexes.size())
        return false;
    const auto before = captureMovementLayout(true);
    if (!before) return false;
    const auto expected = MovementPlan::nestBatch(*before, indexes);
    if (!expected) return false;
    std::vector<int> headerIds;
    for (const auto& entry : *before)
        if (entry.kind == MovementPlan::Kind::Separator) headerIds.push_back(entry.id);
    auto expansion = captureExpansionState(headerIds);
    MO2_TRACE(QStringLiteral("batch nest selected ids=%1").arg(Diagnostic::ids(indexes)));
    if (!applyPlannedMovement(*before, *expected, []() { return true; })) return false;
    m_pendingBatchNest = true;
    if (expansionContextMatches(expansion)) {
        restoreExpansionState(expansion);
        preserveHistorySelection(indexes, snapshot());
        queueBatchNestView(std::move(expansion), indexes, snapshot());
    }
    MO2_TRACE(QStringLiteral("batch nest selection verified=%1 actual=%2")
        .arg(MovementPlan::exactSelection(indexes, selectedModIndexes()) ? 1 : 0)
        .arg(Diagnostic::ids(selectedModIndexes())));
    return true;
}

// Snapshot exact priority IDs and the metadata that determines tree membership.
// The new planner is intentionally limited to contiguous native priorities.
std::optional<MovementPlan::Layout> Plugin::captureMovementLayout(bool verifyTree) const {
    using namespace MovementPlan;
    if (!m_modListView || !m_modListView->m_core->currentProfile() ||
        !m_modListView->hasCollapsibleSeparators() ||
        m_modListView->sortOrder() != Qt::AscendingOrder ||
        m_modListView->sortColumn() != ModList::COL_PRIORITY) return std::nullopt;
    auto profile = m_modListView->m_core->currentProfile();
    Layout layout;
    bool specialTail = false;
    for (const auto& [priority, index] : profile->getAllIndexesByPriority()) {
        if (static_cast<int>(priority) != static_cast<int>(layout.size())) return std::nullopt;
        const auto mod = ModInfo::getByIndex(index);
        if (!mod) return std::nullopt;
        const bool special = mod->hasAutomaticPriority() || mod->isBackup() || mod->isOverwrite();
        if (special) specialTail = true;
        else if (specialTail) return std::nullopt;
        const auto kind = special ? Kind::Special : mod->isSeparator() ? Kind::Separator : Kind::Mod;
        layout.push_back({static_cast<int>(index), kind,
            kind == Kind::Separator ? getNest(mod) : 0,
            kind == Kind::Separator ? getMaxSize(mod) : -1});
    }
    if (layout.size() != static_cast<size_t>(ModInfo::getNumMods())) return std::nullopt;
    const auto membership = owners(layout);
    if (!membership) return std::nullopt;
    if (verifyTree) {
        auto* proxy = m_modListView->m_byPriorityProxy;
        for (const auto& e : layout) {
            const auto found = proxy->m_IndexToItem.find(e.id);
            if (found == proxy->m_IndexToItem.end() || !found->second->parent) return std::nullopt;
            const auto* parent = found->second->parent;
            const int actual = parent == &proxy->m_Root ? -1 : static_cast<int>(parent->index);
            if (actual != membership->at(e.id)) return std::nullopt;
        }
    }
    return layout;
}

std::optional<MovementPlan::Layout> Plugin::plannedLayout() {
    return s_instance ? s_instance->captureMovementLayout(true) : std::nullopt;
}

// Resolve the exact full group in the current view, including grandchildren
// for main separators. Reject filtered or changed membership before selecting.
static bool resolveGroupSelection(QAbstractItemModel* model, const std::vector<int>& group,
                                  QItemSelection& desired, QModelIndex* resolvedHeader = nullptr) {
    if (!model || group.empty()) return false;
    QModelIndex headerIndex;
    for (int rootRow = 0; rootRow < model->rowCount() && !headerIndex.isValid(); ++rootRow) {
        const auto rootIndex = model->index(rootRow, 0);
        const auto rootId = rootIndex.data(ModList::IndexRole);
        if (rootId.isValid() && rootId.toInt() == group.front()) {
            headerIndex = rootIndex;
            break;
        }
        for (int childRow = 0; childRow < model->rowCount(rootIndex); ++childRow) {
            const auto childIndex = model->index(childRow, 0, rootIndex);
            const auto childId = childIndex.data(ModList::IndexRole);
            if (childId.isValid() && childId.toInt() == group.front()) {
                headerIndex = childIndex;
                break;
            }
        }
    }
    if (!headerIndex.isValid()) return false;
    std::vector<int> actual;
    const auto appendRow = [&](const QModelIndex& selectedIndex) {
        const auto idValue = selectedIndex.data(ModList::IndexRole);
        if (!selectedIndex.isValid() || !idValue.isValid()) return false;
        actual.push_back(idValue.toInt());
        desired.select(selectedIndex, selectedIndex);
        return true;
    };
    if (!appendRow(headerIndex)) return false;
    for (int childRow = 0; childRow < model->rowCount(headerIndex); ++childRow) {
        const auto childIndex = model->index(childRow, 0, headerIndex);
        if (!appendRow(childIndex)) return false;
        for (int grandchildRow = 0; grandchildRow < model->rowCount(childIndex); ++grandchildRow) {
            const auto grandchildIndex = model->index(grandchildRow, 0, childIndex);
            if (!appendRow(grandchildIndex) || model->hasChildren(grandchildIndex)) return false;
        }
    }
    if (actual != group) return false;
    if (resolvedHeader) *resolvedHeader = headerIndex;
    return true;
}

// Resolve headers by stable mod identity in the current view model, including
// children hidden by a collapsed main separator. Filtered-out headers are not
// captured; ambiguous identities invalidate the view-state operation.
static std::optional<std::map<int, QPersistentModelIndex>> expansionHeaderIndexes(
    QAbstractItemModel* model, const std::vector<int>& headerIds) {
    if (!model) return std::nullopt;
    const std::set<int> wanted(headerIds.begin(), headerIds.end());
    std::map<int, QPersistentModelIndex> resolvedHeaders;
    const auto addHeader = [&](const QModelIndex& headerIndex) {
        const auto headerValue = headerIndex.data(ModList::IndexRole);
        if (!headerIndex.isValid() || !headerValue.isValid() || !wanted.contains(headerValue.toInt())) return true;
        return resolvedHeaders.emplace(headerValue.toInt(), QPersistentModelIndex(headerIndex)).second;
    };
    for (int rootRow = 0; rootRow < model->rowCount(); ++rootRow) {
        const auto rootIndex = model->index(rootRow, 0);
        if (!addHeader(rootIndex)) return std::nullopt;
        for (int childRow = 0; childRow < model->rowCount(rootIndex); ++childRow)
            if (!addHeader(model->index(childRow, 0, rootIndex))) return std::nullopt;
    }
    return resolvedHeaders;
}

Plugin::ExpansionState Plugin::captureExpansionState(const std::vector<int>& headerIds) const {
    ExpansionState state;
    auto* view = m_modListView;
    if (!view || !m_settings || !m_settings->pluginState() || !view->hasCollapsibleSeparators() ||
        !view->model() || !view->selectionModel() || view->sortOrder() != Qt::AscendingOrder ||
        view->sortColumn() != ModList::COL_PRIORITY) return state;
    state.view = view;
    state.model = view->model();
    state.selection = view->selectionModel();
    state.profilePath = m_settings->m_organizer.profilePath();
    state.epoch = m_selectionEpoch;
    if (state.profilePath.isEmpty()) return state;
    const auto resolvedHeaders = expansionHeaderIndexes(state.model.data(), headerIds);
    if (!resolvedHeaders) return state;
    for (const auto& [headerId, headerIndex] : *resolvedHeaders)
        state.headers.emplace_back(headerId, view->isExpanded(headerIndex));
    MO2_TRACE(QStringLiteral("expansion captured expected=%1").arg(Diagnostic::pairs(state.headers)));
    return state;
}

bool Plugin::expansionContextMatches(const ExpansionState& state) const {
    auto* view = state.view.data();
    return view && state.model && state.selection && m_settings && m_modListView == view &&
        view->model() == state.model.data() && view->selectionModel() == state.selection.data() &&
        m_selectionEpoch == state.epoch && !state.profilePath.isEmpty() &&
        m_settings->m_organizer.profilePath() == state.profilePath && m_settings->pluginState() &&
        view->hasCollapsibleSeparators() && view->sortOrder() == Qt::AscendingOrder &&
        view->sortColumn() == ModList::COL_PRIORITY;
}

void Plugin::restoreExpansionState(const ExpansionState& state) {
    if (state.headers.empty()) return;
    if (!expansionContextMatches(state)) {
        MO2_TRACE(QStringLiteral("expansion restore skipped: stale context"));
        return;
    }
    std::vector<int> headerIds;
    for (const auto& expansionEntry : state.headers) headerIds.push_back(expansionEntry.first);
    const auto resolvedHeaders = expansionHeaderIndexes(state.model.data(), headerIds);
    if (!resolvedHeaders || resolvedHeaders->size() != state.headers.size()) {
        MO2_TRACE(QStringLiteral("expansion restore skipped: missing or ambiguous headers"));
        return;
    }
    // Main headers first, then child headers. Opening a main header may invoke
    // native expansion behavior, so its children's saved states are applied last.
    for (bool nested : {false, true}) {
        for (const auto& [headerId, wasExpanded] : state.headers) {
            const auto& headerIndex = resolvedHeaders->at(headerId);
            if (!expansionContextMatches(state) || !headerIndex.isValid() ||
                headerIndex.data(ModList::IndexRole).toInt() != headerId) {
                MO2_TRACE(QStringLiteral("expansion restore stopped: context changed"));
                return;
            }
            if (headerIndex.parent().isValid() != nested) continue;
            if (state.view->isExpanded(headerIndex) != wasExpanded)
                state.view->setExpanded(headerIndex, wasExpanded);
        }
    }
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
    std::vector<std::pair<int, bool>> actualExpansion;
    if (expansionContextMatches(state)) {
        for (const auto& [headerId, headerIndex] : *resolvedHeaders)
            if (headerIndex.isValid() && headerIndex.data(ModList::IndexRole).toInt() == headerId)
                actualExpansion.emplace_back(headerId, state.view->isExpanded(headerIndex));
    }
    MO2_TRACE(QStringLiteral("expansion restored verified=%1 expected=%2 actual=%3")
        .arg(actualExpansion == state.headers ? 1 : 0)
        .arg(Diagnostic::pairs(state.headers), Diagnostic::pairs(actualExpansion)));
#endif
}

void Plugin::queueExpansionRestore(ExpansionState state) {
    if (state.headers.empty()) return;
    QTimer::singleShot(0, this, [this, state = std::move(state)]() {
        restoreExpansionState(state);
    });
}

// Remember only explicitly detached headers, never historical model pointers.
// Both sides must be resolved in the same live context after a verified commit.
std::optional<Plugin::BatchDetachExpansion> Plugin::rememberBatchDetachExpansion(
    const ExpansionState& before, const ExpansionState& after,
    const std::vector<int>& headers) const {
    if (headers.size() < 2 || !expansionContextMatches(before) ||
        !expansionContextMatches(after) || before.headers.size() != headers.size() ||
        after.headers.size() != headers.size()) return std::nullopt;
    const std::set<int> wanted(headers.begin(), headers.end());
    if (wanted.size() != headers.size()) return std::nullopt;
    std::set<int> beforeIds, afterIds;
    for (const auto& item : before.headers) beforeIds.insert(item.first);
    for (const auto& item : after.headers) afterIds.insert(item.first);
    if (beforeIds != wanted || afterIds != wanted) return std::nullopt;
    return BatchDetachExpansion{before.headers, after.headers};
}

// Restore the recorded side unless the user has changed a header since
// the last recorded side. A visible override follows that header across
// subsequent Undo/Redo cycles of this entry; unrelated headers stay live.
void Plugin::applyBatchDetachExpansion(ExpansionState& current,
    std::optional<BatchDetachExpansion>& remembered, bool redo) const {
    if (!remembered || !expansionContextMatches(current)) return;
    auto& source = redo ? remembered->before : remembered->after;
    auto& desired = redo ? remembered->after : remembered->before;
    if (source.size() != desired.size() || desired.size() < 2) return;
    const std::map<int, bool> sourceStates(source.begin(), source.end());
    const std::map<int, bool> targetStates(desired.begin(), desired.end());
    const std::map<int, bool> liveStates(current.headers.begin(), current.headers.end());
    if (sourceStates.size() != source.size() || targetStates.size() != desired.size() ||
        liveStates.size() != current.headers.size()) return;
    for (const auto& saved : sourceStates) {
        if (!targetStates.contains(saved.first) || !liveStates.contains(saved.first)) {
            MO2_TRACE(QStringLiteral("batch detach history expansion skipped: missing headers"));
            return;
        }
    }
    for (auto& item : current.headers) {
        const auto saved = sourceStates.find(item.first);
        if (saved == sourceStates.end()) continue;
        if (item.second != saved->second) {
            for (auto& rememberedState : source)
                if (rememberedState.first == item.first) rememberedState.second = item.second;
            for (auto& rememberedState : desired)
                if (rememberedState.first == item.first) rememberedState.second = item.second;
            MO2_TRACE(QStringLiteral("batch detach history manual expansion override id=%1 expanded=%2")
                .arg(item.first).arg(item.second ? 1 : 0));
        } else item.second = targetStates.at(item.first);
    }
    MO2_TRACE(QStringLiteral("batch detach history expansion direction=%1 expected=%2")
        .arg(redo ? QStringLiteral("redo") : QStringLiteral("undo"))
        .arg(Diagnostic::pairs(desired)));
}

// Batch-only post-layout check. Use the same identity/context checks as
// the established view-state machinery; never change priority or metadata.
void Plugin::queueBatchNestView(ExpansionState state, std::vector<int> ids, Snapshot committed) {
    QTimer::singleShot(0, this, [this, state = std::move(state), ids = std::move(ids),
        committed = std::move(committed)]() {
        if (!expansionContextMatches(state) || !(snapshot() == committed)) return;
        restoreExpansionState(state);
        if (!expansionContextMatches(state) || !(snapshot() == committed)) return;
        const auto observed = selectedModIndexes();
        if (!MovementPlan::selectionMayContinue(ids, observed)) {
            MO2_TRACE(QStringLiteral("batch nest selection skipped: unrelated selection"));
            return;
        }
        preserveHistorySelection(ids, committed);
        MO2_TRACE(QStringLiteral("batch nest deferred selection verified=%1 expected=%2 actual=%3")
            .arg(MovementPlan::exactSelection(ids, selectedModIndexes()) ? 1 : 0)
            .arg(Diagnostic::ids(ids), Diagnostic::ids(selectedModIndexes())));
    });
}

// Preserve only the verified pre-drop selection, not the receiving group's
// potentially larger positional membership. Run after native drag cleanup and
// expansion restoration, without changing priorities or drop classification.
void Plugin::queuePreservedMainView(ExpansionState state, std::vector<int> ids, Snapshot committed) {
    QTimer::singleShot(0, this, [this, state = std::move(state), ids = std::move(ids),
        committed = std::move(committed)]() {
        restoreExpansionState(state);
        if (!expansionContextMatches(state) || m_settings->automaticAdoption() ||
            !(snapshot() == committed)) {
            MO2_TRACE(QStringLiteral("preserve drop selection skipped: stale context or layout"));
            return;
        }
        const auto observed = selectedModIndexes();
        MO2_TRACE(QStringLiteral("preserve drop selection expected=%1 observed=%2")
            .arg(Diagnostic::ids(ids), Diagnostic::ids(observed)));
        // Do not overwrite an unrelated selection. Missing selected identities
        // are recoverable; newly acquired positional members are not selected.
        if (!MovementPlan::selectionMayContinue(ids, observed)) {
            MO2_TRACE(QStringLiteral("preserve drop selection skipped: unrelated selection"));
            return;
        }
        if (!MovementPlan::exactSelection(ids, observed))
            preserveHistorySelection(ids, committed);
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
        if (expansionContextMatches(state)) {
            const auto actualSelection = selectedModIndexes();
            std::vector<int> headerIds;
            for (const auto& entry : state.headers) headerIds.push_back(entry.first);
            const auto resolved = expansionHeaderIndexes(state.model.data(), headerIds);
            std::vector<std::pair<int, bool>> actualExpansion;
            if (resolved && resolved->size() == state.headers.size()) {
                for (const auto& entry : state.headers) {
                    const auto& index = resolved->at(entry.first);
                    if (index.isValid() && index.data(ModList::IndexRole).toInt() == entry.first)
                        actualExpansion.emplace_back(entry.first, state.view->isExpanded(index));
                }
            }
            MO2_TRACE(QStringLiteral("preserve drop selection verified=%1 expected=%2 actual=%3 expansion_verified=%4")
                .arg(MovementPlan::exactSelection(ids, actualSelection) ? 1 : 0)
                .arg(Diagnostic::ids(ids), Diagnostic::ids(actualSelection))
                .arg(actualExpansion == state.headers ? 1 : 0));
        }
#endif
    });
}

// Refresh the view selection after Qt's native drag cleanup, never by issuing
// another drop. The committed group is resolved again through the current view
// model; old QModelIndexes are deliberately not retained across layout changes.
void Plugin::queueAdoptedSelection(const std::vector<int>& originalGroup,
    const MovementPlan::Layout& expected, bool mainGroup) {
    auto* plugin = s_instance;
    if (!plugin || !plugin->m_modListView) return;
    if (!mainGroup) plugin->m_pendingAdoptionMove = originalGroup;
    const auto group = mainGroup && plugin->m_pendingMainSelectionLayout
        ? MovementPlan::mainAdoptedSelection(*plugin->m_pendingMainSelectionLayout, expected, originalGroup)
        : MovementPlan::adoptedSelection(expected, originalGroup);
    if (!group) return;
    // This callback is reached only after the adoption commit verifies; record
    // its selection transition alongside the existing organizational history.
    plugin->m_pendingAdoptionSelection = MovementPlan::SelectionTransition{originalGroup, *group};
    auto* view = plugin->m_modListView;
    if (!view->model() || !view->selectionModel()) return;
    const auto epoch = plugin->m_selectionEpoch;
    const auto profilePath = plugin->m_settings->m_organizer.profilePath();
    MO2_TRACE(QStringLiteral("adoption selection queued ids=%1").arg(Diagnostic::ids(*group)));
    QTimer::singleShot(0, plugin, [plugin, guardedView = QPointer<ModListView>(view),
        guardedModel = QPointer<QAbstractItemModel>(view->model()),
        guardedSelection = QPointer<QItemSelectionModel>(view->selectionModel()),
        epoch, profilePath, mainGroup, group = *group]() {
        auto* liveView = guardedView.data();
        if (!liveView || !guardedModel || !guardedSelection || plugin->m_modListView != liveView ||
            liveView->model() != guardedModel.data() || liveView->selectionModel() != guardedSelection.data() ||
            plugin->m_selectionEpoch != epoch || profilePath.isEmpty() ||
            plugin->m_settings->m_organizer.profilePath() != profilePath ||
            !plugin->m_settings->pluginState() || !plugin->m_settings->automaticAdoption() ||
            !liveView->hasCollapsibleSeparators() || liveView->sortOrder() != Qt::AscendingOrder ||
            liveView->sortColumn() != ModList::COL_PRIORITY) {
            MO2_TRACE(QStringLiteral("adoption selection skipped: stale context"));
            return;
        }
        if (mainGroup) {
            const auto layout = plugin->captureMovementLayout(true);
            if (!layout || !MovementPlan::historyGroupMatches(*layout, group)) {
                MO2_TRACE(QStringLiteral("main adoption selection skipped: membership or layout"));
                return;
            }
        }
        QItemSelection desired;
        if (!resolveGroupSelection(guardedModel.data(), group, desired)) {
            MO2_TRACE(QStringLiteral("adoption selection skipped: group not fully visible or membership changed"));
            return;
        }
        const auto observed = plugin->selectedModIndexes();
        if (!MovementPlan::selectionMayContinue(group, observed)) {
            MO2_TRACE(QStringLiteral("adoption selection skipped: unrelated selection"));
            return;
        }
        // The selected rows are now the exact group, including hidden descendants.
        if (observed.size() != group.size())
            guardedSelection->select(desired, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        MO2_TRACE(QStringLiteral("adoption selection actual ids=%1").arg(Diagnostic::ids(plugin->selectedModIndexes())));
    });
}

// Shared commit gate for the two new operations. No metadata is written until
// the priority plan has succeeded. Reuse exact existing history restoration
// on failure; never report a failed recovery as a successful history action.
bool Plugin::applyPlannedMovement(const MovementPlan::Layout& before,
    const MovementPlan::Layout& expected, const std::function<bool()>& move) {
    MO2_TRACE_SCOPE("applyPlannedMovement");
    auto* plugin = s_instance;
    if (!plugin || plugin->m_restoring || before == expected ||
        plugin->captureMovementLayout(true) != before) return false;
    const auto saved = plugin->snapshot();
    if (saved.profilePath.isEmpty()) return false;
    auto* view = plugin->m_modListView;
    auto profile = view->m_core->currentProfile();
    struct PaintGuard {
        QWidget* widget;
        bool restore;
        ~PaintGuard() { if (restore) widget->setUpdatesEnabled(true); }
    } paint{view, view->updatesEnabled()};
    if (paint.restore) view->setUpdatesEnabled(false);
    auto sameProfile = [&]() {
        return view->m_core->currentProfile() == profile &&
            plugin->m_settings->m_organizer.profilePath() == saved.profilePath;
    };
    auto exactPriorities = [&]() {
        if (!sameProfile()) return false;
        size_t i = 0;
        for (const auto& [priority, index] : profile->getAllIndexesByPriority()) {
            if (i >= expected.size() || static_cast<int>(priority) != static_cast<int>(i) ||
                static_cast<int>(index) != expected[i].id) return false;
            ++i;
        }
        return i == expected.size();
    };
    bool committed = false;
    try {
        if (move() && exactPriorities()) {
            // Do not conceal an unexpected metadata write from native callbacks.
            // Only planned differences are permitted in the commit phase.
            std::map<int, MovementPlan::Entry> original;
            for (const auto& e : before) original.emplace(e.id, e);
            const auto nativeState = plugin->captureMovementLayout(false);
            bool metadataIntact = nativeState.has_value() && nativeState->size() == expected.size();
            if (metadataIntact) {
                for (const auto& e : *nativeState) {
                    const auto found = original.find(e.id);
                    if (found == original.end() || found->second != e) {
                        metadataIntact = false;
                        break;
                    }
                }
            }
            if (metadataIntact) {
                for (const auto& e : expected) {
                    if (e.kind != MovementPlan::Kind::Separator) continue;
                    if (!sameProfile()) break;
                    const auto mod = ModInfo::getByIndex(e.id);
                    if (original.at(e.id).depth != e.depth) setNest(mod, e.depth);
                    if (original.at(e.id).limit != e.limit) setMaxSize(mod, e.limit);
                }
                if (sameProfile()) {
                    Utils::modListLayoutChanged(*view);
                    committed = plugin->captureMovementLayout(true) == expected;
                }
            }
        }
    } catch (...) { committed = false; }
    MO2_TRACE(QStringLiteral("planned commit verified=%1").arg(committed ? 1 : 0));
    if (committed) return true;
    bool recovered = false;
    try {
        recovered = sameProfile() && (plugin->snapshot() == saved || plugin->restore(saved));
        recovered = recovered && plugin->captureMovementLayout(true) == before;
    } catch (...) { recovered = false; }
    MO2_TRACE(QStringLiteral("planned recovery verified=%1").arg(recovered ? 1 : 0));
    if (!recovered) {
        plugin->m_plannedRecoveryFailed = true;
        MOBase::reportError(tr("MO2 Essentials could not verify recovery of a separator movement. Stop organizing this profile and restore your backup before continuing."));
    }
    return false;
}

// One action can detach multiple complete groups. Each former main keeps its
// remaining mods; selected groups become independent main separators in their
// original relative order, immediately before the next main separator.
bool Plugin::detachSelectedGroup() {
    MO2_TRACE_SCOPE("detachSelectedGroup");
    if (!m_modListView || !m_modListView->m_core->currentProfile() ||
        m_modListView->sortOrder() != Qt::AscendingOrder ||
        m_modListView->sortColumn() != ModList::COL_PRIORITY) return false;
    const auto indexes = selectedModIndexes();
    std::vector<int> headers;
    const int header = selectedDetachSeparator(&headers);
    if (header == -2 || indexes.empty()) return false;
    if (header < 0) return detachNormalMods(indexes, true);
    const auto before = plannedLayout();
    if (!before) return false;
    const auto plan = MovementPlan::detach(*before, headers);
    if (!plan) return false;
    auto* core = m_modListView->m_core;
    auto profile = core->currentProfile();
    auto* model = m_modListView->m_byPriorityProxy->sourceModel();
    const auto profilePath = m_settings->m_organizer.profilePath();
    MO2_TRACE(QStringLiteral("separator detach headers=%1 batches=%2").arg(Diagnostic::ids(headers)).arg(static_cast<qulonglong>(plan->moves.size())));
    const auto detachExpansionBefore = headers.size() > 1 ? captureExpansionState(headers) : ExpansionState{};
    const bool committed = applyPlannedMovement(*before, plan->expected, [&]() {
        auto current = *before;
        auto sameProfile = [&]() { return core->currentProfile() == profile && m_settings->m_organizer.profilePath() == profilePath; };
        auto actual = [&]() {
            std::vector<int> order;
            if (!sameProfile()) return order;
            for (const auto& [priority, id] : profile->getAllIndexesByPriority()) {
                if (static_cast<int>(priority) != static_cast<int>(order.size())) return std::vector<int>{};
                order.push_back(static_cast<int>(id));
            }
            return order;
        };
        for (const auto& step : plan->moves) {
            const auto next = MovementPlan::moveBefore(current, step);
            if (!next || !sameProfile()) return false;
            const auto desired = MovementPlan::ids(*next);
            auto observed = actual();
            if (observed != MovementPlan::ids(current)) return false;
            if (observed != desired) {
                // All IDs are above a real anchor. Native batch preserves their
                // original order, including the separator header itself.
                if (step.ids.size() > 1) tryNativeBatch(model, profile, step.ids, step.anchor, true);
                observed = actual();
                const bool verified = observed == desired;
                MO2_TRACE(QStringLiteral("separator batch verified=%1 anchor=%2 count=%3").arg(verified ? 1 : 0).arg(step.anchor).arg(static_cast<qulonglong>(step.ids.size())));
                if (!verified) {
                    // Only repair the selected entries when the native batch
                    // preserved the complete ID set and all unselected order.
                    const std::set<int> selected(step.ids.begin(), step.ids.end());
                    auto untouched = [&](const std::vector<int>& order) {
                        std::vector<int> result;
                        for (int id : order) if (!selected.contains(id)) result.push_back(id);
                        return result;
                    };
                    auto sorted = observed, expectedIds = desired;
                    std::sort(sorted.begin(), sorted.end());
                    std::sort(expectedIds.begin(), expectedIds.end());
                    if (sorted != expectedIds || untouched(observed) != untouched(desired)) return false;
                    MO2_TRACE(QStringLiteral("separator batch fallback anchor=%1").arg(step.anchor));
                    for (int id : step.ids) {
                        if (!sameProfile()) return false;
                        const int old = profile->getModPriority(id);
                        const int anchor = profile->getModPriority(step.anchor);
                        if (old < 0 || anchor < 0) return false;
                        const int target = anchor - (old < anchor ? 1 : 0);
                        if (old != target) MO2_TRACE_MOVE(profile, core->modList()->changeModPriority(id, target), id, target);
                    }
                    if (actual() != desired) return false;
                }
            }
            current = *next;
        }
        return true;
    });
    if (committed && headers.size() > 1) {
        m_pendingBatchDetachMove = MovementPlan::historyDetachBlock(
            MovementPlan::ids(*before), MovementPlan::ids(plan->expected), plan->moves);
        if (m_pendingBatchDetachMove.empty()) m_pendingBatchDetachSequence = plan->moves;
        const auto detachExpansionAfter = captureExpansionState(headers);
        m_pendingBatchDetachExpansion = rememberBatchDetachExpansion(
            detachExpansionBefore, detachExpansionAfter, headers);
        if (m_pendingBatchDetachExpansion) {
            MO2_TRACE(QStringLiteral("batch detach expansion remembered before=%1 after=%2")
                .arg(Diagnostic::pairs(m_pendingBatchDetachExpansion->before),
                     Diagnostic::pairs(m_pendingBatchDetachExpansion->after)));
        }
    }
    return committed;
}

Plugin::Snapshot Plugin::snapshot() const {
 Snapshot result;
 result.profilePath = m_settings->m_organizer.profilePath();
 if (!m_modListView || !m_modListView->m_core->currentProfile()) return result;
 auto profile = m_modListView->m_core->currentProfile();
 for (const auto& [priority, index] : profile->getAllIndexesByPriority()) {
  (void)priority;
  result.order.push_back(index);
  const auto mod = ModInfo::getByIndex(index);
  if (mod && mod->isSeparator()) { result.depths.emplace_back(index, getNest(mod)); result.sizes.emplace_back(index, getMaxSize(mod)); }
 }
 if (result.profilePath == m_detachState.profilePath && result.order == m_detachState.order &&
     result.depths == m_detachState.depths && result.sizes == m_detachState.sizes)
  result.detachOrders = m_detachState.detachOrders;
 return result;
}

bool Plugin::restore(const Snapshot& state, const std::vector<int>* adoptionMove,
    const std::vector<MovementPlan::Move>* detachSequence) {
 MO2_TRACE_SCOPE("restore");
 MO2_TRACE(QStringLiteral("expected order=%1 depths=%2 sizes=%3").arg(Diagnostic::ids(state.order)).arg(Diagnostic::pairs(state.depths)).arg(Diagnostic::pairs(state.sizes)));
 if (m_restoring || state.order.empty() || !m_modListView || !m_modListView->m_core->currentProfile()) return false;
 auto* core = m_modListView->m_core;
 auto profile = core->currentProfile();
 const auto current = snapshot();
 if (state.profilePath.isEmpty() || current.profilePath != state.profilePath) return false;
 if (current.order.size() != state.order.size()) return false;
 auto beforeSorted = current.order, afterSorted = state.order;
 std::sort(beforeSorted.begin(), beforeSorted.end());
 std::sort(afterSorted.begin(), afterSorted.end());
 if (beforeSorted != afterSorted) return false;
 m_restoring = true;
 struct RestoreGuard {
  bool& restoring;
  QWidget* widget;
  bool repaint;
  ~RestoreGuard() { restoring = false; if (repaint) widget->setUpdatesEnabled(true); }
 } guard{m_restoring, m_modListView, m_modListView->updatesEnabled()};
 if (guard.repaint) guard.widget->setUpdatesEnabled(false);
 for (const auto& [index, depth] : state.depths) {
  auto mod = ModInfo::getByIndex(index);
  if (mod && mod->isSeparator() && getNest(mod) != depth) setNest(mod, depth);
 }
 // Preserve a longest already-ordered subsequence to minimize native moves.
 // Use the old restoration path if priorities are not a contiguous range.
 bool contiguous = true;
 for (size_t i = 0; i < current.order.size(); ++i)
  if (profile->getModPriority(current.order[i]) != static_cast<int>(i)) contiguous = false;
 // Only a recorded, verified adoption or complete group move may use this fast path. Re-prove the
 // exact permutation against the complete target history snapshot before a
 // native call. The old restore remains authoritative if the batch misses.
 bool fastVerified = false;
 if (contiguous && adoptionMove && !adoptionMove->empty() &&
     current.depths.size() == state.depths.size() && m_modListView->hasCollapsibleSeparators() &&
     m_modListView->sortOrder() == Qt::AscendingOrder && m_modListView->sortColumn() == ModList::COL_PRIORITY) {
  const auto step = MovementPlan::historyBlockMove(current.order, state.order, *adoptionMove);
  if (step) {
   const auto anchorMod = ModInfo::getByIndex(step->anchor);
   const bool regular = anchorMod && !anchorMod->hasAutomaticPriority() &&
       !anchorMod->isBackup() && !anchorMod->isOverwrite() &&
       std::all_of(step->ids.begin(), step->ids.end(), [](int id) {
        const auto mod = ModInfo::getByIndex(id);
        return mod && !mod->hasAutomaticPriority() && !mod->isBackup() && !mod->isOverwrite();
       });
   if (regular) {
    const bool down = profile->getModPriority(step->ids.front()) < profile->getModPriority(step->anchor);
    MO2_TRACE(QStringLiteral("history fast restore anchor=%1 ids=%2").arg(step->anchor).arg(Diagnostic::ids(step->ids)));
    tryNativeBatch(m_modListView->m_byPriorityProxy->sourceModel(), profile, step->ids, step->anchor, down);
    if (core->currentProfile() != profile || m_settings->m_organizer.profilePath() != state.profilePath) return false;
    std::vector<int> actual;
    contiguous = true;
    for (const auto& [priority, index] : profile->getAllIndexesByPriority()) {
     if (static_cast<int>(priority) != static_cast<int>(actual.size())) contiguous = false;
     actual.push_back(static_cast<int>(index));
    }
    fastVerified = contiguous && actual == state.order;
    auto actualSorted = actual;
    std::sort(actualSorted.begin(), actualSorted.end());
    if (actualSorted != afterSorted) {
     MO2_TRACE(QStringLiteral("history fast restore rejected: ID set changed"));
     MOBase::reportError(tr("MO2 Essentials could not verify the mod identities during history restoration. Stop organizing this profile and restore your backup before continuing."));
     return false;
    }
    MO2_TRACE(QStringLiteral("history fast restore verified=%1; fallback=%2").arg(fastVerified ? 1 : 0).arg(fastVerified ? 0 : 1));
   }
  }
 }
 if (contiguous && detachSequence && !detachSequence->empty() &&
     current.depths.size() == state.depths.size() && m_modListView->hasCollapsibleSeparators() &&
     m_modListView->sortOrder() == Qt::AscendingOrder && m_modListView->sortColumn() == ModList::COL_PRIORITY) {
  const auto sequence = MovementPlan::historyDetachSequence(current.order, state.order, *detachSequence);
  const auto regularId = [](int id) {
   const auto mod = ModInfo::getByIndex(id);
   return mod && !mod->hasAutomaticPriority() && !mod->isBackup() && !mod->isOverwrite();
  };
  if (sequence && std::all_of(sequence->begin(), sequence->end(), [&](const auto& move) {
       return regularId(move.anchor) && std::all_of(move.ids.begin(), move.ids.end(), regularId);
      })) {
   auto predicted = current.order;
   bool allVerified = true;
   for (const auto& move : *sequence) {
    const auto first = std::search(predicted.begin(), predicted.end(), move.ids.begin(), move.ids.end());
    if (first == predicted.end()) { allVerified = false; break; }
    predicted.erase(first, first + static_cast<std::ptrdiff_t>(move.ids.size()));
    const auto insertAt = std::find(predicted.begin(), predicted.end(), move.anchor);
    if (insertAt == predicted.end()) { allVerified = false; break; }
    predicted.insert(insertAt, move.ids.begin(), move.ids.end());
    const bool down = profile->getModPriority(move.ids.front()) < profile->getModPriority(move.anchor);
    MO2_TRACE(QStringLiteral("history multi restore anchor=%1 ids=%2").arg(move.anchor).arg(Diagnostic::ids(move.ids)));
    tryNativeBatch(m_modListView->m_byPriorityProxy->sourceModel(), profile, move.ids, move.anchor, down);
    if (core->currentProfile() != profile || m_settings->m_organizer.profilePath() != state.profilePath) return false;
    std::vector<int> observed;
    contiguous = true;
    for (const auto& [priority, index] : profile->getAllIndexesByPriority()) {
     if (static_cast<int>(priority) != static_cast<int>(observed.size())) contiguous = false;
     observed.push_back(static_cast<int>(index));
    }
    auto observedSorted = observed;
    std::sort(observedSorted.begin(), observedSorted.end());
    if (observedSorted != afterSorted) {
     MO2_TRACE(QStringLiteral("history multi restore rejected: ID set changed"));
     MOBase::reportError(tr("MO2 Essentials could not verify the mod identities during history restoration. Stop organizing this profile and restore your backup before continuing."));
     return false;
    }
    allVerified = contiguous && observed == predicted;
    MO2_TRACE(QStringLiteral("history multi step verified=%1").arg(allVerified ? 1 : 0));
    if (!allVerified) break;
   }
   fastVerified = allVerified && predicted == state.order;
   MO2_TRACE(QStringLiteral("history multi restore verified=%1; fallback=%2").arg(fastVerified ? 1 : 0).arg(fastVerified ? 0 : 1));
  }
 }
 if (contiguous && !fastVerified) {
  std::vector<int> tails, ends, previous(state.order.size(), -1);
  std::vector<bool> keep(state.order.size(), false);
  for (int i = 0; i < static_cast<int>(state.order.size()); ++i) {
   const int priority = profile->getModPriority(state.order[i]);
   auto it = std::lower_bound(tails.begin(), tails.end(), priority);
   const auto slot = static_cast<size_t>(it - tails.begin());
   if (slot > 0) previous[i] = ends[slot - 1];
   if (it == tails.end()) { tails.push_back(priority); ends.push_back(i); }
   else { *it = priority; ends[slot] = i; }
  }
  if (!ends.empty()) for (int i = ends.back(); i >= 0; i = previous[i]) keep[i] = true;
  // Batch adjacent target runs that lie entirely on one side of their
  // successor. Native drop preserves their current relative order.
  auto* model = m_modListView->m_byPriorityProxy->sourceModel();
  for (int end = static_cast<int>(state.order.size()) - 2; end >= 0;) {
   if (keep[end]) { --end; continue; }
   const int anchor = state.order[end + 1];
   const int anchorPriority = profile->getModPriority(anchor);
   const bool down = profile->getModPriority(state.order[end]) < anchorPriority;
   int begin = end;
   auto eligible = [&](int pos) {
    const auto mod = ModInfo::getByIndex(state.order[pos]);
    const int priority = profile->getModPriority(state.order[pos]);
    return !keep[pos] && mod && !mod->isSeparator() && !mod->isBackup() &&
      !mod->isOverwrite() && priority >= 0 &&
      (down ? priority < anchorPriority : priority > anchorPriority);
   };
   if (!eligible(end)) { --end; continue; }
   while (begin > 0 && eligible(begin - 1) &&
          profile->getModPriority(state.order[begin - 1]) <
          profile->getModPriority(state.order[begin])) --begin;
   if (end > begin) {
    std::vector<int> moving(state.order.begin() + begin, state.order.begin() + end + 1);
    tryNativeBatch(model, profile, moving, anchor, down);
   }
   end = begin - 1;
  }
  // Recompute the retained subsequence after native batches. The original
  // fallback below remains authoritative if the drop did not behave as expected.
  tails.clear(); ends.clear();
  std::fill(previous.begin(), previous.end(), -1);
  std::fill(keep.begin(), keep.end(), false);
  for (int i = 0; i < static_cast<int>(state.order.size()); ++i) {
   const int priority = profile->getModPriority(state.order[i]);
   auto it = std::lower_bound(tails.begin(), tails.end(), priority);
   const auto slot = static_cast<size_t>(it - tails.begin());
   if (slot > 0) previous[i] = ends[slot - 1];
   if (it == tails.end()) { tails.push_back(priority); ends.push_back(i); }
   else { *it = priority; ends[slot] = i; }
  }
  if (!ends.empty()) for (int i = ends.back(); i >= 0; i = previous[i]) keep[i] = true;
  for (int i = static_cast<int>(state.order.size()) - 1; i >= 0; --i) {
   if (keep[i]) continue;
   const int oldPriority = profile->getModPriority(state.order[i]);
   int target = static_cast<int>(state.order.size()) - 1;
   if (i + 1 < static_cast<int>(state.order.size())) {
    target = profile->getModPriority(state.order[i + 1]);
    if (oldPriority < target) --target;
   }
   if (oldPriority != target) MO2_TRACE_MOVE(profile, core->modList()->changeModPriority(state.order[i], target), state.order[i], target);
  }
 }
 // Retain the established restoration as a fallback and verify each priority.
 for (size_t i = 0; i < state.order.size(); ++i) {
  if (profile->getModPriority(state.order[i]) != static_cast<int>(i))
   MO2_TRACE_MOVE(profile, core->modList()->changeModPriority(state.order[i], static_cast<int>(i)), state.order[i], static_cast<int>(i));
 }
 // Intermediate priority changes can rebuild the tree and normalize depths.
 for (const auto& [index, depth] : state.depths) {
  auto mod = ModInfo::getByIndex(index);
  if (mod && mod->isSeparator() && getNest(mod) != depth) setNest(mod, depth);
 }
 for (const auto& [index, size] : state.sizes) {
  const auto mod = ModInfo::getByIndex(index);
  if (mod && getMaxSize(mod) != size) setMaxSize(mod, size);
 }
 Utils::modListLayoutChanged(*m_modListView);
 m_detachState = state;
 const auto restored = snapshot();
 MO2_TRACE(QStringLiteral("restore verified=%1 actual order=%2 depths=%3 sizes=%4").arg(restored == state ? 1 : 0).arg(Diagnostic::ids(restored.order)).arg(Diagnostic::pairs(restored.depths)).arg(Diagnostic::pairs(restored.sizes)));
 return restored == state;
}

void Plugin::appendHistory(const Snapshot& before, const Snapshot& after) {
 if (before.order.empty() || after.order.empty() || before.profilePath.isEmpty() || before.profilePath != after.profilePath) return;
 if (before == after) return;
 if (m_undo.size() >= 30) m_undo.erase(m_undo.begin());
 // Record the separate group candidate only if both full permutations are proven.
 if (!m_pendingAdoptionMove.empty() ||
     !MovementPlan::historyBlockMove(before.order, after.order, m_pendingGroupMove) ||
     !MovementPlan::historyBlockMove(after.order, before.order, m_pendingGroupMove))
    m_pendingGroupMove.clear();
 if (!m_pendingGroupMove.empty())
    MO2_TRACE(QStringLiteral("history group queued ids=%1").arg(Diagnostic::ids(m_pendingGroupMove)));
 // This candidate is independent of drag/adoption selection history.
 if (!MovementPlan::historyBlockMove(before.order, after.order, m_pendingBatchDetachMove) ||
     !MovementPlan::historyBlockMove(after.order, before.order, m_pendingBatchDetachMove))
    m_pendingBatchDetachMove.clear();
 if (!m_pendingBatchDetachMove.empty())
    MO2_TRACE(QStringLiteral("history batch detach queued ids=%1").arg(Diagnostic::ids(m_pendingBatchDetachMove)));
 if (!MovementPlan::historyDetachSequence(before.order, after.order, m_pendingBatchDetachSequence) ||
     !MovementPlan::historyDetachSequence(after.order, before.order, m_pendingBatchDetachSequence))
    m_pendingBatchDetachSequence.clear();
 if (!m_pendingBatchDetachSequence.empty())
    MO2_TRACE(QStringLiteral("history multi detach queued blocks=%1").arg(static_cast<qulonglong>(m_pendingBatchDetachSequence.size())));
 m_undo.push_back({before, after, std::move(m_pendingAdoptionSelection), std::move(m_pendingAdoptionMove), std::move(m_pendingGroupMove), std::nullopt, m_pendingBatchNest, std::move(m_pendingBatchDetachExpansion), std::move(m_pendingBatchDetachMove), std::move(m_pendingBatchDetachSequence)});
 m_redo.clear();
}

void Plugin::queueGroupMove(const std::vector<int>& group) {
    if (!s_instance || s_instance->m_restoring) return;
    s_instance->m_pendingGroupMove = group;
    if (group.empty()) return;
    const auto header = ModInfo::getByIndex(group.front());
    if (!header || !header->isSeparator() || getNest(header) != 0) return;
    if (s_instance->m_settings->automaticAdoption())
        s_instance->m_pendingMainSelectionLayout = s_instance->captureMovementLayout(true);
    // Preserve complete main groups containing sub-separators in either
    // ownership mode, independent of whether the move actually adopts mods.
    std::vector<int> headerIds{group.front()};
    for (auto groupId : group) {
        if (groupId == group.front()) continue;
        const auto childMod = ModInfo::getByIndex(groupId);
        if (childMod && childMod->isSeparator() && getNest(childMod) == 1)
            headerIds.push_back(groupId);
    }
    if (headerIds.size() < 2) return;
    auto expansion = s_instance->captureExpansionState(headerIds);
    if (expansion.headers.size() == headerIds.size()) {
        if (!s_instance->m_settings->automaticAdoption()) {
            const auto selected = s_instance->selectedModIndexes();
            const auto* selection = expansion.selection.data();
            if (selection && static_cast<std::size_t>(selection->selectedRows().size()) == selected.size() &&
                MovementPlan::exactSelection(group, selected)) {
                s_instance->m_pendingPreserveSelection = selected;
                MO2_TRACE(QStringLiteral("preserve drop selection captured ids=%1").arg(Diagnostic::ids(selected)));
            } else {
                MO2_TRACE(QStringLiteral("preserve drop selection capture skipped: unresolved or partial selection"));
            }
        }
        s_instance->m_pendingMainExpansion = std::move(expansion);
    }
}

// A partial main-group drop is not a complete-group history/adoption move.
// Verify only its observed priority permutation, without altering any movement.
static bool verifiedPartialExpansionMove(const std::vector<int>& before,
    const std::vector<int>& after, const std::vector<int>& moving) {
    if (before.size() != after.size() || before == after || moving.size() < 2 ||
        moving.size() >= before.size()) return false;
    const std::set<int> movingIds(moving.begin(), moving.end());
    const std::set<int> beforeIds(before.begin(), before.end());
    const std::set<int> afterIds(after.begin(), after.end());
    if (movingIds.size() != moving.size() || beforeIds.size() != before.size() ||
        afterIds.size() != after.size() || beforeIds != afterIds) return false;
    std::vector<int> selectedBefore, selectedAfter, remainingBefore, remainingAfter;
    for (int modId : before)
        (movingIds.contains(modId) ? selectedBefore : remainingBefore).push_back(modId);
    for (int modId : after)
        (movingIds.contains(modId) ? selectedAfter : remainingAfter).push_back(modId);
    return selectedBefore == moving && selectedAfter == moving &&
        remainingBefore == remainingAfter &&
        std::search(after.begin(), after.end(), moving.begin(), moving.end()) != after.end();
}

void Plugin::queuePartialMainExpansion(const std::vector<int>& group, const std::vector<int>& moving) {
    auto* plugin = s_instance;
    if (!plugin || plugin->m_restoring || group.empty() || moving.empty() ||
        moving.front() != group.front() || moving.size() >= group.size()) return;
    const auto header = ModInfo::getByIndex(group.front());
    if (!header || !header->isSeparator() || getNest(header) != 0) return;
    const std::set<int> groupIds(group.begin(), group.end());
    const std::set<int> movingIds(moving.begin(), moving.end());
    if (groupIds.size() != group.size() || movingIds.size() != moving.size() ||
        !std::includes(groupIds.begin(), groupIds.end(), movingIds.begin(), movingIds.end())) return;
    std::vector<int> headerIds{group.front()};
    bool movingNestedHeader = false;
    for (int groupId : group) {
        if (groupId == group.front()) continue;
        const auto childMod = ModInfo::getByIndex(groupId);
        if (childMod && childMod->isSeparator() && getNest(childMod) == 1) {
            headerIds.push_back(groupId);
            if (movingIds.contains(groupId)) movingNestedHeader = true;
        }
    }
    if (!movingNestedHeader) return;
    auto expansion = plugin->captureExpansionState(headerIds);
    if (expansion.headers.size() != headerIds.size()) return;
    plugin->m_pendingPartialMainExpansion = std::move(expansion);
    plugin->m_pendingPartialExpansionMove = moving;
    MO2_TRACE(QStringLiteral("partial main expansion captured selected=%1 group=%2")
        .arg(moving.size()).arg(group.size()));
}

bool Plugin::recordMovement(bool track, const std::function<bool()>& operation) {
 auto* plugin = s_instance;
 if (!track || !plugin || plugin->m_restoring) return operation();
 ++plugin->m_selectionEpoch;
 plugin->m_pendingBatchNest = false;
 plugin->m_pendingBatchDetachExpansion.reset();
 plugin->m_pendingBatchDetachMove.clear();
 plugin->m_pendingBatchDetachSequence.clear();
 plugin->m_pendingAdoptionSelection.reset();
 plugin->m_pendingAdoptionMove.clear();
 plugin->m_pendingGroupMove.clear();
 plugin->m_pendingMainSelectionLayout.reset();
 plugin->m_pendingMainExpansion.reset();
 plugin->m_pendingPreserveSelection.clear();
 plugin->m_pendingPartialMainExpansion.reset();
 plugin->m_pendingPartialExpansionMove.clear();
 MO2_TRACE_SCOPE("recordMovement");
 const auto before = plugin->snapshot();
 MO2_TRACE(QStringLiteral("before order=%1 depths=%2 sizes=%3").arg(Diagnostic::ids(before.order)).arg(Diagnostic::pairs(before.depths)).arg(Diagnostic::pairs(before.sizes)));
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
 // Log the ID/name mapping once per recorded action, not per native move.
 try {
  for (int id : before.order) {
   const auto mod = ModInfo::getByIndex(id);
   if (mod) MO2_TRACE(QStringLiteral("mod id=%1 name=%2").arg(id).arg(mod->name()));
  }
 } catch (...) {}
#endif
 plugin->m_plannedRecoveryFailed = false;
 const bool result = operation();
 const auto after = plugin->snapshot();
 MO2_TRACE(QStringLiteral("after result=%1 order=%2 depths=%3 sizes=%4").arg(result ? 1 : 0).arg(Diagnostic::ids(after.order)).arg(Diagnostic::pairs(after.depths)).arg(Diagnostic::pairs(after.sizes)));
 plugin->m_detachState = after;
 if (plugin->m_plannedRecoveryFailed) {
  plugin->m_undo.clear(); plugin->m_redo.clear();
  plugin->m_plannedRecoveryFailed = false;
 } else {
  const auto& movingGroup = plugin->m_pendingGroupMove;
  if (plugin->m_pendingMainSelectionLayout && before.profilePath == after.profilePath &&
      MovementPlan::historyBlockMove(before.order, after.order, movingGroup) &&
      MovementPlan::historyBlockMove(after.order, before.order, movingGroup)) {
      const auto committedLayout = plugin->captureMovementLayout(true);
      if (committedLayout && MovementPlan::ids(*committedLayout) == after.order)
          queueAdoptedSelection(movingGroup, *committedLayout, true);
  }
  // Run after the existing adoption selection callback and native drag cleanup.
  // A verified complete block move is required even when no mods were adopted.
  if (plugin->m_pendingMainExpansion && before.profilePath == after.profilePath &&
      before.order != after.order &&
      MovementPlan::historyBlockMove(before.order, after.order, movingGroup) &&
      MovementPlan::historyBlockMove(after.order, before.order, movingGroup)) {
      if (!plugin->m_pendingPreserveSelection.empty())
          plugin->queuePreservedMainView(std::move(*plugin->m_pendingMainExpansion),
              std::move(plugin->m_pendingPreserveSelection), after);
      else
          plugin->queueExpansionRestore(std::move(*plugin->m_pendingMainExpansion));
  }
  // The partial view-state path never qualifies a group for selection or history.
  if (plugin->m_pendingPartialMainExpansion) {
      if (before.profilePath == after.profilePath && before.depths == after.depths &&
          verifiedPartialExpansionMove(before.order, after.order, plugin->m_pendingPartialExpansionMove)) {
          MO2_TRACE(QStringLiteral("partial main expansion queued: verified priority permutation"));
          plugin->queueExpansionRestore(std::move(*plugin->m_pendingPartialMainExpansion));
      } else {
          MO2_TRACE(QStringLiteral("partial main expansion skipped: unverified movement"));
      }
  }
  plugin->appendHistory(before, after);
 }
 plugin->m_pendingBatchNest = false;
 plugin->m_pendingBatchDetachExpansion.reset();
 plugin->m_pendingBatchDetachMove.clear();
 plugin->m_pendingBatchDetachSequence.clear();
 plugin->m_pendingAdoptionSelection.reset();
 plugin->m_pendingAdoptionMove.clear();
 plugin->m_pendingGroupMove.clear();
 plugin->m_pendingMainSelectionLayout.reset();
 plugin->m_pendingMainExpansion.reset();
 plugin->m_pendingPreserveSelection.clear();
 plugin->m_pendingPartialMainExpansion.reset();
 plugin->m_pendingPartialExpansionMove.clear();
 return result;
}

bool Plugin::recordAction(bool (Plugin::*operation)()) {
 return recordMovement(true, [this, operation]() { return (this->*operation)(); });
}

// A history replay is not a drag, so the native restore has already completed
// when this runs. Re-resolve indexes in the rebuilt model; never move priorities.
void Plugin::reconcileHistorySelection(const HistoryEntry& entry, bool redo) {
    if (!entry.adoption || !m_modListView || !m_settings->pluginState()) return;
    const auto& transition = *entry.adoption;
    const auto& group = redo ? transition.after : transition.before;
    const auto& state = redo ? entry.after : entry.before;
    if (state.profilePath.isEmpty() || m_settings->m_organizer.profilePath() != state.profilePath) return;
    const auto layout = captureMovementLayout(true);
    if (!layout || !MovementPlan::historyGroupMatches(*layout, group)) {
        MO2_TRACE(QStringLiteral("history selection skipped: membership or layout"));
        return;
    }
    auto* view = m_modListView;
    auto* model = view->model();
    auto* selection = view->selectionModel();
    if (!model || !selection) return;
    QItemSelection desired;
    if (!resolveGroupSelection(model, group, desired)) {
        MO2_TRACE(QStringLiteral("history selection skipped: group not fully visible or membership changed"));
        return;
    }
    const auto observed = selectedModIndexes();
    // The expanded group is the union of the before and after membership.
    // Native layout updates may discard rows but must not introduce other IDs.
    if (!MovementPlan::selectionMayContinue(transition.after, observed)) {
        MO2_TRACE(QStringLiteral("history selection skipped: unrelated selection"));
        return;
    }
    if (!MovementPlan::exactSelection(group, observed))
        selection->select(desired, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    MO2_TRACE(QStringLiteral("history selection direction=%1 expected=%2 actual=%3")
        .arg(redo ? QStringLiteral("redo") : QStringLiteral("undo"))
        .arg(Diagnostic::ids(group)).arg(Diagnostic::ids(selectedModIndexes())));
}

// Preserve the exact pre-action manual selection by stable identity, not by
// QModelIndex. Resolve all rows before changing anything. Filtered/missing
// rows are deliberately not guessed, and an empty selection stays empty.
void Plugin::preserveHistorySelection(const std::vector<int>& ids, const Snapshot& state) {
    if (!m_modListView || !m_settings->pluginState() || state.profilePath.isEmpty() ||
        m_settings->m_organizer.profilePath() != state.profilePath) return;
    auto* model = m_modListView->model();
    auto* selection = m_modListView->selectionModel();
    if (!model || !selection) return;
    const auto observed = selectedModIndexes();
    if (MovementPlan::exactSelection(ids, observed)) {
        MO2_TRACE(QStringLiteral("history manual selection unchanged ids=%1").arg(Diagnostic::ids(ids)));
        return;
    }
    if (ids.empty()) {
        selection->clearSelection();
        MO2_TRACE(QStringLiteral("history manual selection expected= actual=%1").arg(Diagnostic::ids(selectedModIndexes())));
        return;
    }
    const std::set<int> wanted(ids.begin(), ids.end());
    std::set<int> resolved;
    QItemSelection desired;
    std::vector<QModelIndex> parents{QModelIndex()};
    while (!parents.empty()) {
        const auto parent = parents.back();
        parents.pop_back();
        for (int row = 0; row < model->rowCount(parent); ++row) {
            const auto index = model->index(row, 0, parent);
            if (!index.isValid()) continue;
            const auto value = index.data(ModList::IndexRole);
            if (value.isValid() && wanted.contains(value.toInt())) {
                if (!resolved.insert(value.toInt()).second) {
                    MO2_TRACE(QStringLiteral("history manual selection skipped: ambiguous identity"));
                    return;
                }
                desired.select(index, index);
            }
            if (model->hasChildren(index)) parents.push_back(index);
        }
    }
    if (resolved != wanted) {
        MO2_TRACE(QStringLiteral("history manual selection skipped: missing visible identities expected=%1 observed=%2")
            .arg(Diagnostic::ids(ids)).arg(Diagnostic::ids(observed)));
        return;
    }
    selection->select(desired, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    MO2_TRACE(QStringLiteral("history manual selection expected=%1 actual=%2")
        .arg(Diagnostic::ids(ids)).arg(Diagnostic::ids(selectedModIndexes())));
}

bool Plugin::undoAction() {
 ++m_selectionEpoch;
 MO2_TRACE_SCOPE("undoAction");
 if (m_undo.empty()) return false;
 auto entry = m_undo.back();
 const auto current = snapshot();
 if (!(current == entry.after)) {
  m_undo.clear(); m_redo.clear(); return false;
 }
 // Full groups follow membership. Partial selections with the receiving
 // header selected lose only the adopted members displaced by this Undo.
 // Capture current expansion preferences; batch detachment alone uses saved header states.
 std::vector<int> headerIds;
 for (const auto& depthEntry : current.depths) headerIds.push_back(depthEntry.first);
 auto expansion = captureExpansionState(headerIds);
 applyBatchDetachExpansion(expansion, entry.batchDetachExpansion, false);
 const auto selectionBefore = selectedModIndexes();
 const bool follow = entry.adoption && MovementPlan::historySelectionMayFollow(*entry.adoption, false, selectionBefore);
 const bool adoptionHistory = !entry.adoptionMove.empty();
 const auto epoch = m_selectionEpoch;
 const auto view = QPointer<ModListView>(m_modListView);
 const auto model = QPointer<QAbstractItemModel>(view ? view->model() : nullptr);
 const auto selectionModel = QPointer<QItemSelectionModel>(view ? view->selectionModel() : nullptr);
 const bool validSelection = selectionModel &&
     static_cast<std::size_t>(selectionModel->selectedRows().size()) == selectionBefore.size();
 MO2_TRACE(QStringLiteral("history selection pre direction=undo follow=%1 ids=%2")
     .arg(follow ? 1 : 0).arg(Diagnostic::ids(selectionBefore)));
 const auto* fastMove = adoptionHistory ? &entry.adoptionMove :
     (!entry.groupMove.empty() ? &entry.groupMove :
      (entry.batchDetachMove.empty() ? nullptr : &entry.batchDetachMove));
 if (!restore(entry.before, fastMove, &entry.batchDetachSequence)) return false;
 m_undo.pop_back(); m_redo.push_back(entry);
 m_redo.back().partialRedoSelection.reset();
 MO2_TRACE(QStringLiteral("history selection after native ids=%1").arg(Diagnostic::ids(selectedModIndexes())));
 if ((adoptionHistory || !entry.groupMove.empty() || entry.batchNest) && validSelection && epoch == m_selectionEpoch && view && model && selectionModel &&
     m_modListView == view.data() && view->model() == model.data() && view->selectionModel() == selectionModel.data()) {
  if (follow) reconcileHistorySelection(entry, false);
  else {
   auto desired = selectionBefore;
   bool verifiedMembership = false;
   if (entry.adoption && !entry.adoption->before.empty() &&
       std::find(selectionBefore.begin(), selectionBefore.end(), entry.adoption->before.front()) != selectionBefore.end()) {
    const auto layout = captureMovementLayout(true);
    verifiedMembership = layout && MovementPlan::historyGroupMatches(*layout, entry.adoption->before);
    if (verifiedMembership) {
     desired = MovementPlan::undoPartialAdoptionSelection(*entry.adoption, selectionBefore);
     if (desired != selectionBefore)
      MO2_TRACE(QStringLiteral("history undo displaced selection before=%1 expected=%2")
          .arg(Diagnostic::ids(selectionBefore)).arg(Diagnostic::ids(desired)));
    } else {
     MO2_TRACE(QStringLiteral("history undo displaced selection skipped: membership or layout"));
    }
   }
   preserveHistorySelection(desired, entry.before);
   if (verifiedMembership && epoch == m_selectionEpoch && !m_redo.empty()) {
    m_redo.back().partialRedoSelection = MovementPlan::partialRedoSelection(
        *entry.adoption, selectionBefore, selectedModIndexes());
    if (m_redo.back().partialRedoSelection)
     MO2_TRACE(QStringLiteral("history partial redo remembered before=%1 after=%2")
         .arg(Diagnostic::ids(m_redo.back().partialRedoSelection->before))
         .arg(Diagnostic::ids(m_redo.back().partialRedoSelection->after)));
   }
  }
 } else if (adoptionHistory || !entry.groupMove.empty() || entry.batchNest) {
  MO2_TRACE(QStringLiteral("history selection skipped: stale context or unresolved preselection"));
 }
 // Preserve view state after all organizational and selection work. Recheck
 // once after queued native UI updates, unless a newer user action intervenes.
 restoreExpansionState(expansion);
 if (entry.batchNest && validSelection && expansionContextMatches(expansion))
    queueBatchNestView(std::move(expansion), selectionBefore, snapshot());
 else queueExpansionRestore(std::move(expansion));
 return true;
}

bool Plugin::redoAction() {
 ++m_selectionEpoch;
 MO2_TRACE_SCOPE("redoAction");
 if (m_redo.empty()) return false;
 auto entry = m_redo.back();
 const auto current = snapshot();
 if (!(current == entry.before)) {
  m_undo.clear(); m_redo.clear(); return false;
 }
 // A matching remembered partial Undo takes precedence over full-group follow.
 // A changed selection uses the ordinary manual/full selection rules.
 // Capture current expansion preferences; batch detachment alone uses saved header states.
 std::vector<int> headerIds;
 for (const auto& depthEntry : current.depths) headerIds.push_back(depthEntry.first);
 auto expansion = captureExpansionState(headerIds);
 applyBatchDetachExpansion(expansion, entry.batchDetachExpansion, true);
 const auto selectionBefore = selectedModIndexes();
 const auto remembered = MovementPlan::redoPartialAdoptionSelection(entry.partialRedoSelection, selectionBefore);
 const bool follow = !remembered && entry.adoption && MovementPlan::historySelectionMayFollow(*entry.adoption, true, selectionBefore);
 const bool adoptionHistory = !entry.adoptionMove.empty();
 const auto epoch = m_selectionEpoch;
 const auto view = QPointer<ModListView>(m_modListView);
 const auto model = QPointer<QAbstractItemModel>(view ? view->model() : nullptr);
 const auto selectionModel = QPointer<QItemSelectionModel>(view ? view->selectionModel() : nullptr);
 const bool validSelection = selectionModel &&
     static_cast<std::size_t>(selectionModel->selectedRows().size()) == selectionBefore.size();
 MO2_TRACE(QStringLiteral("history selection pre direction=redo follow=%1 ids=%2")
     .arg(follow ? 1 : 0).arg(Diagnostic::ids(selectionBefore)));
 const auto* fastMove = adoptionHistory ? &entry.adoptionMove :
     (!entry.groupMove.empty() ? &entry.groupMove :
      (entry.batchDetachMove.empty() ? nullptr : &entry.batchDetachMove));
 if (!restore(entry.after, fastMove, &entry.batchDetachSequence)) return false;
 m_redo.pop_back(); m_undo.push_back(entry);
 m_undo.back().partialRedoSelection.reset();
 MO2_TRACE(QStringLiteral("history selection after native ids=%1").arg(Diagnostic::ids(selectedModIndexes())));
 if ((adoptionHistory || !entry.groupMove.empty() || entry.batchNest) && validSelection && epoch == m_selectionEpoch && view && model && selectionModel &&
     m_modListView == view.data() && view->model() == model.data() && view->selectionModel() == selectionModel.data()) {
  if (follow) reconcileHistorySelection(entry, true);
  else if (remembered && entry.adoption) {
   const auto layout = captureMovementLayout(true);
   if (layout && MovementPlan::historyGroupMatches(*layout, entry.adoption->after)) {
    preserveHistorySelection(*remembered, entry.after);
    MO2_TRACE(QStringLiteral("history partial redo expected=%1 actual=%2")
        .arg(Diagnostic::ids(*remembered)).arg(Diagnostic::ids(selectedModIndexes())));
   } else preserveHistorySelection(selectionBefore, entry.after);
  } else preserveHistorySelection(selectionBefore, entry.after);
 } else if (adoptionHistory || !entry.groupMove.empty() || entry.batchNest) {
  MO2_TRACE(QStringLiteral("history selection skipped: stale context or unresolved preselection"));
 }
 // Preserve view state after all organizational and selection work. Recheck
 // once after queued native UI updates, unless a newer user action intervenes.
 restoreExpansionState(expansion);
 if (entry.batchNest && validSelection && expansionContextMatches(expansion))
    queueBatchNestView(std::move(expansion), selectionBefore, snapshot());
 else queueExpansionRestore(std::move(expansion));
 return true;
}

void Plugin::setPreviewOwners(std::set<int> owners, std::set<int> receiving) {
    if (owners == s_previewOwners && receiving == s_previewReceiving) return;
    s_previewOwners = std::move(owners);
    s_previewReceiving = std::move(receiving);
    if (s_instance && s_instance->m_modListView) s_instance->m_modListView->viewport()->update();
}

// Resolve only internal separator drags over another separator in the
// supported ascending-priority tree. Ordinary mods, external drags and all
// unsupported view modes keep the original event path.
std::optional<QPoint> Plugin::separatorDropPosition(const QDropEvent& event) const {
    auto* view = m_modListView;
    if (!view || !m_settings || !m_settings->pluginState() ||
        !view->hasCollapsibleSeparators() || view->sortOrder() != Qt::AscendingOrder ||
        view->sortColumn() != ModList::COL_PRIORITY || view->dragDropOverwriteMode() ||
        event.dropAction() != Qt::MoveAction ||
        (event.source() != view && event.source() != view->viewport())) return std::nullopt;
    const auto* mime = event.mimeData();
    if (!mime || mime->hasUrls() || !mime->hasText() ||
        mime->text() != QLatin1String(ModListDropInfo::ModText)) return std::nullopt;
    const QPoint pos = event.position().toPoint();
    const auto idx = view->indexAt(pos);
    if (!idx.isValid()) return std::nullopt;
    const auto rect = view->visualRect(idx);
    if (!rect.contains(pos) || !view->viewport()->rect().contains(QPoint(pos.x(), rect.top())))
        return std::nullopt;
    // Never snap outside a clipped row or onto a different item.
    if (!view->viewport()->rect().contains(QPoint(pos.x(), rect.bottom()))) return std::nullopt;
    const auto targetValue = idx.data(ModList::IndexRole);
    if (!targetValue.isValid()) return std::nullopt;
    const int targetId = targetValue.toInt();
    auto* proxy = view->m_byPriorityProxy;
    if (!proxy || targetId < 0) return std::nullopt;
    const auto target = proxy->m_IndexToItem.find(static_cast<unsigned int>(targetId));
    if (target == proxy->m_IndexToItem.end() || !target->second->mod ||
        !target->second->mod->isSeparator()) return std::nullopt;
    const ModListDropInfo info(mime, *view->m_core);
    if (!info.isModDrop()) return std::nullopt;
    const auto& rows = info.rows();
    bool hasSeparator = false;
    bool canNest = m_settings->directSeparatorNesting() &&
        target->second->parent == &proxy->m_Root &&
        (idx.flags() & Qt::ItemIsDropEnabled) && getNest(target->second->mod) == 0;
    for (const int id : rows) {
        if (id < 0 || id == targetId) return std::nullopt;
        const auto found = proxy->m_IndexToItem.find(static_cast<unsigned int>(id));
        if (found == proxy->m_IndexToItem.end() || !found->second->mod ||
            found->second->mod->isBackup() || found->second->mod->isOverwrite()) return std::nullopt;
        const auto* item = found->second.get();
        if (!item->mod->isSeparator()) continue;
        hasSeparator = true;
        if (canNest && (std::any_of(item->children.begin(), item->children.end(),
                [](const auto* child) { return !child->mod || child->mod->isSeparator(); }) ||
            (item->parent && item->parent != &proxy->m_Root &&
                std::find(rows.begin(), rows.end(), static_cast<int>(item->parent->index)) != rows.end())))
            canNest = false;
    }
    if (!hasSeparator) return std::nullopt;
    const auto offset = DropZones::snappedOffset(pos.y() - rect.top(), rect.height(), canNest);
    if (!offset) return std::nullopt;
    const QPoint snapped(pos.x(), rect.top() + *offset);
    if (!view->viewport()->rect().contains(snapped) || view->indexAt(snapped) != idx)
        return std::nullopt;
    return snapped;
}

bool Plugin::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::KeyPress)
        ++m_selectionEpoch;
    if (watched == m_modListView->viewport()) {
        switch (event->type()) {
        case QEvent::DragEnter:
            s_previewDrag = true;
            setPreviewOwners({});
            break;
        case QEvent::DragMove: {
            s_previewDrag = true;
            setPreviewOwners({});
            auto* move = static_cast<QDragMoveEvent*>(event);
            const auto snapped = separatorDropPosition(*move);
            if (!snapped) break;
            // Use the native view's virtual handler (including its native
            // indicator and validation). The patched MO2 header makes it public.
            QDragMoveEvent forwarded(*snapped, move->possibleActions(), move->mimeData(),
                move->buttons(), move->modifiers());
            forwarded.setDropAction(move->dropAction());
            forwarded.setAccepted(move->isAccepted());
            m_modListView->dragMoveEvent(&forwarded);
            move->setDropAction(forwarded.dropAction());
            // Do not cache acceptance for an entire row: crossing its midpoint
            // must cause a fresh drag move even when Qt compresses events.
            const QRect answer(move->position().toPoint(), QSize(1, 1));
            if (forwarded.isAccepted()) move->accept(answer);
            else move->ignore(answer);
            return true;
        }
        case QEvent::Drop: {
            s_previewDrag = false;
            setPreviewOwners({});
            auto* drop = static_cast<QDropEvent*>(event);
            const auto snapped = separatorDropPosition(*drop);
            if (!snapped) break;
            // MO2's native dropEvent reads the current indicator before it
            // delegates to Qt. Refresh that indicator at the same snapped point.
            QDragMoveEvent preview(*snapped, drop->possibleActions(), drop->mimeData(),
                drop->buttons(), drop->modifiers());
            preview.setDropAction(drop->dropAction());
            m_modListView->dragMoveEvent(&preview);
            MO2_TRACE(QStringLiteral("separator drop zone original_y=%1 snapped_y=%2 allowed=%3")
                .arg(drop->position().toPoint().y()).arg(snapped->y()).arg(preview.isAccepted() ? 1 : 0));
            // If native validation rejects the target, do not manufacture a
            // successful drop. Let the viewport clear its native drag state.
            if (!preview.isAccepted()) {
                QDragLeaveEvent leave;
                QCoreApplication::sendEvent(m_modListView->viewport(), &leave);
                drop->ignore();
                return true;
            }
            QDropEvent forwarded(QPointF(*snapped), drop->possibleActions(), drop->mimeData(),
                drop->buttons(), drop->modifiers());
            forwarded.setDropAction(preview.dropAction());
            forwarded.setAccepted(drop->isAccepted());
            m_modListView->dropEvent(&forwarded);
            drop->setDropAction(forwarded.dropAction());
            drop->setAccepted(forwarded.isAccepted());
            return true;
        }
        case QEvent::DragLeave: case QEvent::Hide:
            s_previewDrag = false;
            setPreviewOwners({});
            break;
        default: break;
        }
        return false;
    }
	if (event->type() == QEvent::KeyPress) {
		auto* key = static_cast<QKeyEvent*>(event);
		if (!key->isAutoRepeat() && m_settings->pluginState()) {
			const QKeySequence configured(m_settings->nestHotkey(), QKeySequence::PortableText);
			const QKeyCombination pressed(key->modifiers(), Qt::Key(key->key()));
			const QKeySequence collapse(m_settings->collapseHotkey(), QKeySequence::PortableText);
            const QKeySequence focus(m_settings->focusHotkey(), QKeySequence::PortableText);
            const bool all = !collapse.isEmpty() && collapse[0] == pressed;
            const bool others = !focus.isEmpty() && focus[0] == pressed;
            if ((all || others) && m_modListView->hasFocus() && m_modListView->hasCollapsibleSeparators()) {
                auto* view = m_modListView;
                auto* model = view->model();
                QModelIndex active = view->currentIndex();
                if (active.isValid()) active = active.siblingAtColumn(0);
                if (!all && (!active.isValid() || !view->selectionModel()->isSelected(active))) return true;
                QModelIndex keep = active;
                if (keep.isValid() && !ModInfo::getByIndex(keep.data(ModList::IndexRole).toInt())->isSeparator()) keep = keep.parent();
                if (!all && !keep.isValid()) return true;
                const bool updates = view->updatesEnabled();
                if (updates) view->setUpdatesEnabled(false);
                for (int rootRow = 0; rootRow < model->rowCount(); ++rootRow) {
                    const auto root = model->index(rootRow, 0);
                    if (!model->hasChildren(root)) continue;
                    const bool keepRoot = !all && (root == keep || root == keep.parent());
                    for (int childRow = 0; childRow < model->rowCount(root); ++childRow) {
                        const auto child = model->index(childRow, 0, root);
                        if (!model->hasChildren(child)) continue;
                        if (!all && root == keep) continue;
                        view->setExpanded(child, !all && child == keep);
                    }
                    view->setExpanded(root, keepRoot);
                }
                if (!all && active.isValid()) view->scrollTo(active, QAbstractItemView::EnsureVisible);
                if (updates) view->setUpdatesEnabled(true);
                return true;
            }
            if (!configured.isEmpty() && configured[0] == pressed)
				return recordAction(&Plugin::nestSelectedUnderPrevious);
			const QKeySequence detach(m_settings->detachHotkey(), QKeySequence::PortableText);
			if (!detach.isEmpty() && detach[0] == pressed)
				return recordAction(&Plugin::detachSelectedGroup);
		}
		if (!key->isAutoRepeat() && m_settings->pluginState()) {
			const QKeyCombination pressed(key->modifiers(), Qt::Key(key->key()));
			const QKeySequence undo(m_settings->undoHotkey(), QKeySequence::PortableText);
			if (!undo.isEmpty() && undo[0] == pressed) return undoAction();
			const QKeySequence redo(m_settings->redoHotkey(), QKeySequence::PortableText);
			if (!redo.isEmpty() && redo[0] == pressed) return redoAction();
		}
		return handleSeparatorDialogOpen(*m_modListView, key);
	} else if (event->type() == QEvent::ChildAdded) {
		// If the mod is seprator, change the text "Create separator above" to "Create separator inside".
		auto child = static_cast<QChildEvent*>(event)->child();
		QTimer::singleShot(0, this, [this, guarded = QPointer<QObject>(child)]() {
            auto* child = guarded.data();
            if (!child) return;
			if (strcmp(child->metaObject()->className(), "ModListContextMenu") != 0)
				return;
			auto contextMenu = static_cast<ModListContextMenu*>(child);
            const auto originalActions = contextMenu->actions();
            QAction* insertionPoint = nullptr;
            bool separatorMenu = false;
            for (int i = 0; i < originalActions.size(); ++i) {
                QString title = originalActions[i]->text();
                title.remove('&');
                if (title.contains("Remove Separator", Qt::CaseInsensitive) ||
                    title.contains("Create Backup", Qt::CaseInsensitive)) {
                    separatorMenu = title.contains("Remove Separator", Qt::CaseInsensitive);
                    if (i + 1 < originalActions.size()) insertionPoint = originalActions[i + 1];
                    if (separatorMenu) break;
                }
            }
            auto insert = [&](QAction* item) {
                if (insertionPoint) contextMenu->insertAction(insertionPoint, item);
                else contextMenu->addAction(item);
            };
            const int detachHeader = selectedDetachSeparator();
            std::vector<int> nestHeaders;
            const int nestHeader = selectedNestSeparator(&nestHeaders);
            if (selectedModIndexes().size() > 1 && nestHeader >= 0 && m_settings->pluginState()) {
                auto* nestAction = new QAction(nestHeaders.size() > 1 ? tr("Nest Selected Separators") :
                    (m_settings->debugNaming() ? tr("Nest Under Closest Parent") : tr("Move Under Previous Separator")), contextMenu);
                nestAction->setEnabled(m_modListView->hasCollapsibleSeparators() &&
                    m_modListView->sortOrder() == Qt::AscendingOrder &&
                    m_modListView->sortColumn() == ModList::COL_PRIORITY);
                connect(nestAction, &QAction::triggered, this, [this]() { recordAction(&Plugin::nestSelectedUnderPrevious); });
                insert(nestAction);
            } else if (selectedModIndexes().size() > 1 && detachHeader >= 0 && m_settings->pluginState()) {
                auto* detachAction = new QAction(m_settings->debugNaming() ? tr("Detach Separator with Mods") : tr("Move Out with Mods"), contextMenu);
                detachAction->setEnabled(m_modListView->hasCollapsibleSeparators() &&
                    m_modListView->sortOrder() == Qt::AscendingOrder &&
                    m_modListView->sortColumn() == ModList::COL_PRIORITY);
                connect(detachAction, &QAction::triggered, this, [this]() { recordAction(&Plugin::detachSelectedGroup); });
                insert(detachAction);
            } else if (nestHeaders.size() > 1 && m_settings->pluginState()) {
                auto* nestAction = new QAction(tr("Nest Selected Separators"), contextMenu);
                nestAction->setEnabled(false);
                insert(nestAction);
            } else if (selectedModIndexes().size() > 1 && m_settings->pluginState()) {
                auto* add = new QAction(tr("Add Selected Mods to Closest Separators"), contextMenu);
                auto* remove = new QAction(tr("Remove Selected Mods from Closest Separators"), contextMenu);
                add->setEnabled(nestHeader == -1 && batchNormalMods(true, false));
                remove->setEnabled(detachHeader == -1 && batchNormalMods(false, false));
                connect(add, &QAction::triggered, this, [this]() { recordAction(&Plugin::nestSelectedUnderPrevious); });
                connect(remove, &QAction::triggered, this, [this]() { recordAction(&Plugin::detachSelectedGroup); });
                insert(add);
                insert(remove);
            } else if (separatorMenu) {
                const bool debugNames = m_settings->debugNaming();
                auto* nestAction = new QAction(debugNames ? tr("Nest Under Closest Parent") : tr("Move Under Previous Separator"), contextMenu);
                connect(nestAction, &QAction::triggered, this, [this]() { recordAction(&Plugin::nestSelectedUnderPrevious); });
                auto* detachAction = new QAction(debugNames ? tr("Detach Separator with Mods") : tr("Move Out with Mods"), contextMenu);
                connect(detachAction, &QAction::triggered, this, [this]() { recordAction(&Plugin::detachSelectedGroup); });
                bool canNest = false, canDetach = false, hideSeparatorActions = false;
                if (m_settings->pluginState() && m_modListView->hasCollapsibleSeparators() &&
                    m_modListView->sortOrder() == Qt::AscendingOrder &&
                    m_modListView->sortColumn() == ModList::COL_PRIORITY) {
                    const auto selected = m_modListView->selectionModel()->currentIndex();
                    auto profile = m_modListView->m_core->currentProfile();
                    if (selected.isValid() && profile) {
                        const int selectedIndex = selected.data(ModList::IndexRole).toInt();
                        const auto mod = ModInfo::getByIndex(selectedIndex);
                        if (mod && mod->isSeparator()) {
                            auto* proxy = m_modListView->m_byPriorityProxy;
                            if (getNest(mod) == 1) {
                                if (proxy->m_IndexToItem.contains(selectedIndex)) {
                                    const auto* item = proxy->m_IndexToItem.at(selectedIndex).get();
                                    canDetach = item->parent && item->parent->mod && item->parent->mod->isSeparator();
                                }
                            } else if (proxy->m_IndexToItem.contains(selectedIndex)) {
                                const auto* item = proxy->m_IndexToItem.at(selectedIndex).get();
                                hideSeparatorActions = std::any_of(item->children.begin(), item->children.end(),
                                    [](const auto* entry) { return entry->mod && entry->mod->isSeparator(); });
                                if (!hideSeparatorActions && item->parent == &proxy->m_Root) {
                                    for (const auto* sibling : proxy->m_Root.children) {
                                        if (sibling == item) break;
                                        if (sibling->mod && sibling->mod->isSeparator()) canNest = true;
                                    }
                                }
                            }
                        }
                    }
                }
                nestAction->setEnabled(canNest);
                detachAction->setEnabled(canDetach);
                if (!hideSeparatorActions) {
                    insert(nestAction);
                    insert(detachAction);
                }
            } else if (m_settings->pluginState() && m_modListView->hasCollapsibleSeparators() &&
                       m_modListView->sortOrder() == Qt::AscendingOrder &&
                       m_modListView->sortColumn() == ModList::COL_PRIORITY) {
                const auto selected = m_modListView->selectionModel()->currentIndex();
                if (selected.isValid()) {
                    const int index = selected.data(ModList::IndexRole).toInt();
                    const auto mod = ModInfo::getByIndex(index);
                    if (mod && !mod->isSeparator() && !mod->isBackup() && !mod->isOverwrite()) {
                        auto* proxy = m_modListView->m_byPriorityProxy;
                        auto* item = proxy->m_IndexToItem.at(index).get();
                        auto* parent = item->parent;
                        bool canAdd = false, canRemove = false;
                        if (parent && parent != &proxy->m_Root && parent->mod && parent->mod->isSeparator()) {
                            canRemove = getNest(parent->mod) == 1;
                            if (!canRemove) {
                                for (auto* sibling : parent->children) {
                                    if (sibling == item) break;
                                    if (sibling->mod && sibling->mod->isSeparator()) canAdd = true;
                                }
                            }
                        }
                        auto* add = new QAction(tr("Add Mod to Closest Separator"), contextMenu);
                        auto* remove = new QAction(tr("Remove Mod from Closest Separator"), contextMenu);
                        add->setEnabled(canAdd);
                        remove->setEnabled(canRemove);
                        connect(add, &QAction::triggered, this, [this]() { recordAction(&Plugin::nestSelectedUnderPrevious); });
                        connect(remove, &QAction::triggered, this, [this]() { recordAction(&Plugin::detachSelectedGroup); });
                        insert(add);
                        insert(remove);
                    }
                }
            }
            auto* historyAction = new QWidgetAction(contextMenu);
            auto* historyRow = new QWidget(contextMenu);
            auto* layout = new QHBoxLayout(historyRow);
            layout->setContentsMargins(0, 0, 0, 0);
            layout->setSpacing(0);
            auto* undo = new HistoryMenuButton(tr("Undo"), historyRow);
            auto* redo = new HistoryMenuButton(tr("Redo"), historyRow);
            int height = contextMenu->fontMetrics().height() + 6;
            for (auto* item : originalActions) {
                if (!item->isSeparator() && contextMenu->actionGeometry(item).height() > 0) {
                    height = contextMenu->actionGeometry(item).height();
                    break;
                }
            }
            for (auto* button : {undo, redo}) {
                button->setFlat(true);
                button->setFont(contextMenu->font());
                button->setPalette(contextMenu->palette());
                button->setMouseTracking(true);
                button->setAttribute(Qt::WA_Hover);
                button->setFixedHeight(height);
                button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            }
            auto* divider = new QWidget(historyRow);
            divider->setAutoFillBackground(true);
            divider->setBackgroundRole(QPalette::Mid);
            divider->setFixedWidth(1);
            divider->setFixedHeight(contextMenu->fontMetrics().height());
            layout->addWidget(undo, 1);
            layout->addWidget(divider, 0, Qt::AlignVCenter);
            layout->addWidget(redo, 1);
            const auto current = snapshot();
            undo->setEnabled(!m_undo.empty() && current == m_undo.back().after);
            redo->setEnabled(!m_redo.empty() && current == m_redo.back().before);
            connect(undo, &QPushButton::clicked, this, [this, contextMenu]() { contextMenu->hide(); undoAction(); });
            connect(redo, &QPushButton::clicked, this, [this, contextMenu]() { contextMenu->hide(); redoAction(); });
            historyAction->setDefaultWidget(historyRow);
            insert(historyAction);

			for (auto action : contextMenu->actions()) {
				if (action->text() == contextMenu->metaObject()->tr("All Mods", nullptr)) {
					auto globalContextMenu = static_cast<ModListGlobalContextMenu*>(action->menu());
					connect(globalContextMenu, &QMenu::aboutToShow, [globalContextMenu]() {
						auto actions = globalContextMenu->actions();
						auto metaObject = globalContextMenu->metaObject();
						if (!std::any_of(actions.begin(), actions.end(), [metaObject](auto a) {
								return a->text() == metaObject->tr("Install mod inside... ", nullptr) ||
							           a->text() == metaObject->tr("Create empty mod inside", nullptr);
							}))
							return;
						for (auto action : actions) {
							if (action->text() == metaObject->tr("Create separator above", nullptr)) {
								action->setText(QObject::tr("Create separator inside"));
								break;
							}
						}
					});
				}
			}
		});
	}
	return false;
}

} // namespace SubSeparator
