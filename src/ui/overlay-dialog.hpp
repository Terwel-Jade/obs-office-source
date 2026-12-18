// "Text overlays" editor: add, edit and remove light text overlays on a
// document source. Changes apply live to the source settings; the document
// file is never touched.
#pragma once

#include "render/text-overlay.hpp"

#include <obs.h>

#include <QDialog>

#include <vector>

class QCheckBox;
class QDoubleSpinBox;
class QFontComboBox;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTimer;

namespace oos {

class OverlayDialog : public QDialog {
	Q_OBJECT

public:
	OverlayDialog(obs_source_t *source, QWidget *parent = nullptr);
	~OverlayDialog() override;

private:
	void reloadList();
	void loadEditor(int row);
	void editorChanged();
	void addOverlay();
	void removeOverlay();
	void pickColor(bool background);
	void updateColorButtons();
	void scheduleApply();
	void apply();
	QString itemLabel(const TextOverlay &o) const;

	obs_weak_source_t *weak_ = nullptr;
	std::vector<TextOverlay> overlays_;
	int current_ = -1;
	bool loading_ = false;

	QListWidget *list_;
	QPushButton *addButton_;
	QPushButton *removeButton_;
	QWidget *editor_;
	QPlainTextEdit *text_;
	QSpinBox *page_;
	QFontComboBox *font_;
	QSpinBox *size_;
	QCheckBox *bold_;
	QCheckBox *italic_;
	QCheckBox *underline_;
	QPushButton *color_;
	QCheckBox *background_;
	QPushButton *bgColor_;
	QDoubleSpinBox *x_;
	QDoubleSpinBox *y_;
	QCheckBox *visible_;
	QTimer *applyTimer_;
};

} // namespace oos
