#pragma once
#include <array>
#include <functional>
#include <map>
#include <QFontMetrics>
#include <QGridLayout>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>
#include "plugin.h"
#include "settings.h"
#include "quickreset.h"

namespace SubSeparator {
namespace QuickKeys {

struct Binding {
    const char* setting;
    const char* label;
    const char* initial;
};

inline constexpr std::array<Binding, 6> bindings{{
    {Settings::keys::nestHotkey, "Nest Under Previous Separator", "Ctrl+Alt+S"},
    {Settings::keys::detachHotkey, "Detach with Mods", "Ctrl+Alt+D"},
    {Settings::keys::undoHotkey, "Undo", "Ctrl+Z"},
    {Settings::keys::redoHotkey, "Redo", "Ctrl+R"},
    {Settings::keys::collapseHotkey, "Collapse all separators", "G"},
    {Settings::keys::focusHotkey, "Collapse other separators", "Shift+G"}
}};

inline QString readBinding(MOBase::IOrganizer* organizer, const Binding& item) {
    const auto stored = organizer->pluginSetting(Plugin::NAME, QString::fromLatin1(item.setting));
    return stored.isValid() ? stored.toString() : QString::fromLatin1(item.initial);
}

// Plugin::eventFilter matches a single QKeyCombination on the mod list.
// Capture one press locally so neither MO2 nor the enclosing menu handles it.
class CaptureButton final : public QPushButton {
    MOBase::IOrganizer* m_host;
    const Binding* m_binding;
    QPointer<QLabel> m_hint;

    void finish(const QString& message = {}) {
        setChecked(false);
        const auto stored = readBinding(m_host, *m_binding);
        const auto sequence = QKeySequence(stored, QKeySequence::PortableText);
        auto shown = sequence.toString(QKeySequence::NativeText);
        if (shown.isEmpty()) shown = stored;
        setText(stored.isEmpty() ? tr("Unassigned") : shown.replace(QStringLiteral("&"), QStringLiteral("&&")));
        if (m_hint) m_hint->setText(message.isEmpty() ?
            tr("Choose a shortcut to change it. Esc cancels. Backspace clears.") : message);
    }

    void assign(const QKeySequence& proposed) {
        if (!proposed.isEmpty()) {
            for (const auto& other : bindings) {
                if (&other == m_binding) continue;
                const QKeySequence existing(readBinding(m_host, other), QKeySequence::PortableText);
                if (!existing.isEmpty() && existing[0] == proposed[0]) {
                    finish(tr("Already used by %1. Shortcut unchanged.").arg(QObject::tr(other.label)));
                    return;
                }
            }
        }
        const auto serialized = proposed.isEmpty() ? QStringLiteral("") :
            proposed.toString(QKeySequence::PortableText);
        if (QKeySequence(serialized, QKeySequence::PortableText) != proposed) {
            finish(tr("That shortcut cannot be saved. Choose another combination."));
            return;
        }
        if (readBinding(m_host, *m_binding) != serialized)
            m_host->setPluginSetting(Plugin::NAME, QString::fromLatin1(m_binding->setting), serialized);
        finish(readBinding(m_host, *m_binding) == serialized ?
            tr("Shortcut saved.") : tr("Could not save the shortcut."));
    }

protected:
    bool event(QEvent* input) override {
        if (isChecked()) {
            if (input->type() == QEvent::FocusOut || input->type() == QEvent::Hide) finish();
            if (input->type() == QEvent::ShortcutOverride || input->type() == QEvent::KeyRelease) {
                input->accept();
                return true;
            }
            if (input->type() == QEvent::KeyPress) {
                auto* press = static_cast<QKeyEvent*>(input);
                if (press->isAutoRepeat()) return true;
                switch (press->key()) {
                case Qt::Key_Alt: case Qt::Key_AltGr: case Qt::Key_Control:
                case Qt::Key_Shift: case Qt::Key_Meta: case Qt::Key_unknown:
                    return true;
                case Qt::Key_Escape:
                    finish();
                    return true;
                case Qt::Key_Tab: case Qt::Key_Backtab:
                    finish();
                    return QPushButton::event(input);
                case Qt::Key_Backspace:
                    if (press->modifiers() == Qt::NoModifier) {
                        assign(QKeySequence());
                        return true;
                    }
                    break;
                default: break;
                }
                assign(QKeySequence(press->keyCombination()));
                return true;
            }
        }
        return QPushButton::event(input);
    }

public:
    CaptureButton(QWidget* parent, MOBase::IOrganizer* host, const Binding& item, QLabel* hint)
        : QPushButton(parent), m_host(host), m_binding(&item), m_hint(hint) {
        setProperty("essentialsKeybind", QString::fromLatin1(item.setting));
        setAccessibleName(QObject::tr(item.label));
        setFocusPolicy(Qt::StrongFocus);
        setAutoDefault(false);
        setCheckable(true);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setMinimumWidth(fontMetrics().horizontalAdvance(QStringLiteral("Ctrl+Alt+Shift+F12")) + 24);
        setStyleSheet(QStringLiteral(
            "QPushButton { padding: 5px 10px; border: 1px solid palette(mid); border-radius: 6px; }"
            "QPushButton:hover, QPushButton:focus { border-color: palette(highlight); }"
            "QPushButton:checked { background: palette(highlight); color: palette(highlighted-text); }"));
        connect(this, &QPushButton::clicked, this, [this](bool armed) {
            if (!armed) { finish(); return; }
            setFocus(Qt::OtherFocusReason);
            setText(tr("Press keys…"));
            if (m_hint) m_hint->setText(tr("Press one shortcut. Esc cancels. Backspace clears."));
        });
        finish();
    }

    void installReset(const QuickReset& resetMenu, QLabel* caption) {
        const QKeySequence factory(QString::fromLatin1(m_binding->initial), QKeySequence::PortableText);
        resetMenu.bind(this, caption, factory.toString(QKeySequence::NativeText),
            [this, factory]() {
                return QKeySequence(readBinding(m_host, *m_binding), QKeySequence::PortableText) == factory;
            },
            // A single reset must respect another action using the factory key.
            [this, factory]() { assign(factory); });
    }

    bool resetBinding() {
        const auto initial = QString::fromLatin1(m_binding->initial);
        if (readBinding(m_host, *m_binding) != initial)
            m_host->setPluginSetting(Plugin::NAME, QString::fromLatin1(m_binding->setting), initial);
        finish();
        return readBinding(m_host, *m_binding) == initial;
    }
};
} // namespace QuickKeys

inline std::function<void()> buildQuickKeys(QWidget* page, QVBoxLayout* layout, MOBase::IOrganizer* organizer, const QuickReset& resetMenu) {
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setColumnStretch(0, 3);
    grid->setColumnStretch(1, 2);
    grid->setHorizontalSpacing(16);
    grid->setVerticalSpacing(8);
    auto* hint = new QLabel(page);
    hint->setWordWrap(true);
    hint->setTextFormat(Qt::PlainText);
    hint->setMinimumHeight(2 * hint->fontMetrics().lineSpacing());
    std::array<QPointer<QuickKeys::CaptureButton>, QuickKeys::bindings.size()> editors{};
    int row = 0;
    for (const auto& item : QuickKeys::bindings) {
        auto* caption = new QLabel(QObject::tr(item.label), page);
        caption->setWordWrap(true);
        auto* editor = new QuickKeys::CaptureButton(page, organizer, item, hint);
        editors[static_cast<std::size_t>(row)] = editor;
        caption->setBuddy(editor);
        editor->installReset(resetMenu, caption);
        grid->addWidget(caption, row, 0);
        grid->addWidget(editor, row, 1);
        ++row;
    }
    // A shortcut can also be changed through MO2's own plugin settings.
    // Surface any pre-existing conflicts without rewriting either action.
    std::map<int, QString> assigned;
    for (const auto& item : QuickKeys::bindings) {
        const QKeySequence seq(QuickKeys::readBinding(organizer, item), QKeySequence::PortableText);
        if (seq.isEmpty()) continue;
        const auto actionLabel = QObject::tr(item.label);
        const auto [existing, inserted] = assigned.emplace(seq[0].toCombined(), actionLabel);
        if (!inserted) {
            hint->setText(QObject::tr("Shortcut conflict between %1 and %2.").arg(existing->second, actionLabel));
            break;
        }
    }
    layout->addLayout(grid);
    layout->addWidget(hint);
    return [editors, message = QPointer<QLabel>(hint)] {
        bool saved = true;
        for (const auto& editor : editors)
            if (!editor || !editor->resetBinding()) saved = false;
        if (message) message->setText(saved ? QObject::tr("Default shortcuts restored.") :
                                              QObject::tr("Some shortcuts could not be restored."));
    };
}
} // namespace SubSeparator
