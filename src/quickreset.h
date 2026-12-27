#pragma once

#include <functional>
#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QMap>
#include <QMenu>
#include <QSlider>
#include <QVariant>
#include "settings.h"

namespace SubSeparator {

// Only opt in ordinary preference editors. The profile suspension switch is
// a hierarchy transaction, not a preference. It has no individual reset.
class QuickReset final {
    std::function<void()> m_cancelConfirmation;

public:
    explicit QuickReset(const std::function<void()>& cancelConfirmation)
        : m_cancelConfirmation(cancelConfirmation) {}

    void bind(QWidget* editor, QWidget* caption, const QString& defaultText,
              const std::function<bool()>& atDefault, const std::function<void()>& restore) const {
        const auto cancelConfirmation = m_cancelConfirmation;
        for (auto* target : {editor, caption}) {
            if (!target) continue;
            target->setContextMenuPolicy(Qt::CustomContextMenu);
            QObject::connect(target, &QWidget::customContextMenuRequested, editor,
                [target, editor, defaultText, atDefault, restore, cancelConfirmation](const QPoint& pos) {
                    if (!editor->isEnabled() || !editor->isVisible()) return;
                    cancelConfirmation();
                    // Use a separate transient popup. No nested event loop or
                    // callbacks that outlive the originating editor.
                    auto* choices = new QMenu(editor);
                    choices->setAttribute(Qt::WA_DeleteOnClose);
                    auto* restoreAction = choices->addAction(QObject::tr("Reset to default (%1)").arg(defaultText));
                    restoreAction->setEnabled(!atDefault());
                    QObject::connect(restoreAction, &QAction::triggered, editor, [editor, atDefault, restore]() {
                        if (editor->isEnabled() && editor->isVisible() && !atDefault()) restore();
                    });
                    choices->popup(target->mapToGlobal(pos));
                });
        }
    }

    void installPreferences(QWidget* body) const {
        // Use the same defaults as MO2's plugin editor. Changing the live
        // control uses the normal signal path for persistence and refitting.
        QMap<QString, QVariant> factory;
        for (const auto& setting : Settings::pluginSetting())
            factory.insert(setting.key, setting.defaultValue);
        for (auto* caption : body->findChildren<QLabel*>()) {
            auto* editor = caption->buddy();
            if (!editor) continue;
            auto keyName = editor->property("essentialsSettingKey").toString();
            if (keyName.isEmpty()) keyName = editor->property("essentialsFadeRangeKey").toString();
            if (!factory.contains(keyName)) continue;
            const int initial = factory.value(keyName).toInt();
            if (auto* combo = qobject_cast<QComboBox*>(editor)) {
                const int choiceIndex = combo->findData(initial);
                if (choiceIndex < 0) continue;
                bind(combo, caption, combo->itemText(choiceIndex),
                     [combo, choiceIndex]() { return combo->currentIndex() == choiceIndex; },
                     [combo, choiceIndex]() { combo->setCurrentIndex(choiceIndex); });
            } else if (auto* slider = qobject_cast<QSlider*>(editor)) {
                QString display = QString::number(initial);
                if (editor->property("essentialsFadeRangeKey").isValid()) display += QStringLiteral("%");
                else if (keyName == QString::fromLatin1(Settings::keys::subIndentation)) display += QStringLiteral(" px");
                bind(slider, caption, display,
                     [slider, initial]() { return slider->value() == initial; },
                     [slider, initial]() { slider->setValue(initial); });
            }
        }
        for (auto* option : body->findChildren<QCheckBox*>()) {
            const auto keyName = option->property("essentialsSettingKey").toString();
            if (!factory.contains(keyName)) continue;
            const bool checked = factory.value(keyName).toBool();
            bind(option, nullptr, checked ? QObject::tr("On") : QObject::tr("Off"),
                 [option, checked]() { return option->isChecked() == checked; },
                 [option, checked]() { option->setChecked(checked); });
        }
    }
};
} // namespace SubSeparator
