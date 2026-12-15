#include "dialog.h"

#include <QDialogButtonBox>
#include <QFormLayout>
#include <QSpinBox>

#include <log.h>

#include <mo.h>

#include "override.h"
#include "settings.h"
#include "utils.h"

namespace SubSeparator {

SeparatorDialog::SeparatorDialog(unsigned int index, ModListView& view)
	: QDialog(&view), m_view(view), m_modInfo(ModInfo::getByIndex(index)) {
	if (!m_modInfo->isSeparator()) {
		destroy();
		return;
	}
	setAttribute(Qt::WA_DeleteOnClose);

	auto modName = m_modInfo->name();
	modName = modName.first(modName.size() - 10); // "_separator"
	setWindowTitle(modName + " - Sub-Separator");

	auto form = new QFormLayout(this);

	auto nestEditor = new QSpinBox(this);
	nestEditor->setValue(getNest(m_modInfo));
	form->addRow("nest", nestEditor);
	auto maxSizeEditor = new QSpinBox(this);
	maxSizeEditor->setMinimum(-1);
	maxSizeEditor->setValue(getMaxSize(m_modInfo));
	form->addRow("maxSize", maxSizeEditor);

	auto buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, this);
	form->addRow(buttonBox);

	connect(buttonBox, &QDialogButtonBox::accepted, [this, nestEditor, maxSizeEditor]() {
		setNest(m_modInfo, nestEditor->value());
		setMaxSize(m_modInfo, maxSizeEditor->value());
		Utils::modListLayoutChanged(m_view);
		close();
	});
	connect(buttonBox, &QDialogButtonBox::rejected, [this]() { close(); });

	setModal(true);
	open();
}

bool handleSeparatorDialogOpen(ModListView& view, QKeyEvent* event) {
	// ctrl+shift+enter
	if (!(event->type() == QEvent::KeyPress && (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
			event->modifiers() == (Qt::ControlModifier | Qt::ShiftModifier)))
		return false;
	if (!(view.m_core->currentProfile() && view.selectionModel()->hasSelection()))
		return false;
	auto index = view.selectionModel()->currentIndex();
	if (!index.isValid())
		return false;
	new SeparatorDialog(index.data(ModList::IndexRole).toInt(), view);
	return true;
}

} // namespace SubSeparator
