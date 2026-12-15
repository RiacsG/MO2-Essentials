#pragma once

#include <QDialog>
#include <QSharedPointer>

class ModListView;
class ModInfo;

namespace SubSeparator {

class SeparatorDialog : public QDialog {
	Q_OBJECT

public:
	explicit SeparatorDialog(unsigned int index, ModListView& view);

private:
	ModListView& m_view;
	QSharedPointer<ModInfo> m_modInfo;
};

bool handleSeparatorDialogOpen(ModListView& view, QKeyEvent* event);

} // namespace SubSeparator
