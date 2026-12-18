#include "ui/overlay-dialog.hpp"

#include "office-source.hpp"
#include "source-registry.hpp"

#include <obs-module.h>

#include <QCheckBox>
#include <QColorDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFontComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace oos {

static QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

OverlayDialog::OverlayDialog(obs_source_t *source, QWidget *parent) : QDialog(parent)
{
	setWindowTitle(T("Overlay.Title").arg(QString::fromUtf8(obs_source_get_name(source))));
	setAttribute(Qt::WA_DeleteOnClose);
	weak_ = obs_source_get_weak_source(source);

	list_ = new QListWidget;
	addButton_ = new QPushButton(T("Overlay.Add"));
	removeButton_ = new QPushButton(T("Overlay.Remove"));

	editor_ = new QWidget;
	text_ = new QPlainTextEdit;
	text_->setMaximumHeight(90);
	page_ = new QSpinBox;
	page_->setRange(0, 9999);
	page_->setSpecialValueText(T("Overlay.AllPages"));
	font_ = new QFontComboBox;
	size_ = new QSpinBox;
	size_->setRange(6, 600);
	size_->setSuffix(" px");
	bold_ = new QCheckBox(T("Overlay.Bold"));
	italic_ = new QCheckBox(T("Overlay.Italic"));
	underline_ = new QCheckBox(T("Overlay.Underline"));
	color_ = new QPushButton;
	background_ = new QCheckBox(T("Overlay.Background"));
	bgColor_ = new QPushButton;
	x_ = new QDoubleSpinBox;
	y_ = new QDoubleSpinBox;
	for (QDoubleSpinBox *sb : {x_, y_}) {
		sb->setRange(0.0, 100.0);
		sb->setDecimals(1);
		sb->setSingleStep(1.0);
		sb->setSuffix(" %");
	}
	visible_ = new QCheckBox(T("Overlay.Visible"));

	auto *style = new QHBoxLayout;
	style->addWidget(bold_);
	style->addWidget(italic_);
	style->addWidget(underline_);
	style->addStretch(1);
	auto *colors = new QHBoxLayout;
	colors->addWidget(color_);
	colors->addSpacing(12);
	colors->addWidget(background_);
	colors->addWidget(bgColor_);
	colors->addStretch(1);
	auto *pos = new QHBoxLayout;
	pos->addWidget(new QLabel("X"));
	pos->addWidget(x_);
	pos->addSpacing(12);
	pos->addWidget(new QLabel("Y"));
	pos->addWidget(y_);
	pos->addStretch(1);

	auto *form = new QFormLayout(editor_);
	form->addRow(T("Overlay.Text"), text_);
	form->addRow(T("Overlay.Page"), page_);
	form->addRow(T("Overlay.Font"), font_);
	form->addRow(T("Overlay.Size"), size_);
	form->addRow(T("Overlay.Style"), style);
	form->addRow(T("Overlay.Color"), colors);
	form->addRow(T("Overlay.Position"), pos);
	form->addRow(QString(), visible_);

	auto *listButtons = new QHBoxLayout;
	listButtons->addWidget(addButton_);
	listButtons->addWidget(removeButton_);
	auto *left = new QVBoxLayout;
	left->addWidget(list_, 1);
	left->addLayout(listButtons);

	auto *body = new QHBoxLayout;
	body->addLayout(left, 2);
	body->addWidget(editor_, 3);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
	auto *note = new QLabel(T("Overlay.Note"));
	note->setWordWrap(true);
	note->setStyleSheet("color: #999;");

	auto *layout = new QVBoxLayout(this);
	layout->addLayout(body, 1);
	layout->addWidget(note);
	layout->addWidget(buttons);

	applyTimer_ = new QTimer(this);
	applyTimer_->setSingleShot(true);
	applyTimer_->setInterval(200);
	connect(applyTimer_, &QTimer::timeout, this, &OverlayDialog::apply);

	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);
	connect(addButton_, &QPushButton::clicked, this, &OverlayDialog::addOverlay);
	connect(removeButton_, &QPushButton::clicked, this, &OverlayDialog::removeOverlay);
	connect(list_, &QListWidget::currentRowChanged, this, &OverlayDialog::loadEditor);
	connect(color_, &QPushButton::clicked, this, [this]() { pickColor(false); });
	connect(bgColor_, &QPushButton::clicked, this, [this]() { pickColor(true); });
	connect(text_, &QPlainTextEdit::textChanged, this, &OverlayDialog::editorChanged);
	connect(page_, &QSpinBox::valueChanged, this, &OverlayDialog::editorChanged);
	connect(font_, &QFontComboBox::currentFontChanged, this, &OverlayDialog::editorChanged);
	connect(size_, &QSpinBox::valueChanged, this, &OverlayDialog::editorChanged);
	for (QCheckBox *cb : {bold_, italic_, underline_, background_, visible_})
		connect(cb, &QCheckBox::toggled, this, &OverlayDialog::editorChanged);
	connect(x_, &QDoubleSpinBox::valueChanged, this, &OverlayDialog::editorChanged);
	connect(y_, &QDoubleSpinBox::valueChanged, this, &OverlayDialog::editorChanged);

	if (OfficeSource *os = office_source_from(source))
		overlays_ = os->overlays();
	reloadList();
	list_->setCurrentRow(overlays_.empty() ? -1 : 0);
	loadEditor(list_->currentRow());
	resize(720, 420);
}

OverlayDialog::~OverlayDialog()
{
	if (applyTimer_->isActive())
		apply();
	obs_weak_source_release(weak_);
}

QString OverlayDialog::itemLabel(const TextOverlay &o) const
{
	QString first = QString::fromStdString(o.text).section('\n', 0, 0).trimmed();
	if (first.isEmpty())
		first = T("Overlay.Empty");
	const QString where = o.page < 0 ? T("Overlay.AllPages") : T("Overlay.PageN").arg(o.page + 1);
	return QString("%1  [%2]%3").arg(first, where, o.visible ? QString() : QString(" ") + T("Overlay.Hidden"));
}

void OverlayDialog::reloadList()
{
	const int row = list_->currentRow();
	list_->blockSignals(true);
	list_->clear();
	for (const TextOverlay &o : overlays_)
		list_->addItem(itemLabel(o));
	list_->setCurrentRow(std::min(row, list_->count() - 1));
	list_->blockSignals(false);
	removeButton_->setEnabled(!overlays_.empty());
}

static QString color_style(uint32_t argb)
{
	const QColor c = QColor::fromRgba(argb);
	return QString("QPushButton { background: %1; min-width: 48px; color: %2; }")
		.arg(c.name(QColor::HexRgb), c.lightness() > 128 ? "#000" : "#fff");
}

void OverlayDialog::updateColorButtons()
{
	if (current_ < 0 || current_ >= (int)overlays_.size())
		return;
	const TextOverlay &o = overlays_[(size_t)current_];
	color_->setText(T("Overlay.TextColor"));
	color_->setStyleSheet(color_style(o.color));
	bgColor_->setText(T("Overlay.BackgroundColor"));
	bgColor_->setStyleSheet(color_style(o.bg_color));
	bgColor_->setEnabled(o.background);
}

void OverlayDialog::loadEditor(int row)
{
	current_ = row;
	const bool ok = row >= 0 && row < (int)overlays_.size();
	editor_->setEnabled(ok);
	if (!ok)
		return;
	const TextOverlay &o = overlays_[(size_t)row];
	loading_ = true;
	text_->setPlainText(QString::fromStdString(o.text));
	page_->setValue(o.page < 0 ? 0 : o.page + 1);
	font_->setCurrentFont(QFont(QString::fromStdString(o.font)));
	size_->setValue(o.size);
	bold_->setChecked(o.bold);
	italic_->setChecked(o.italic);
	underline_->setChecked(o.underline);
	background_->setChecked(o.background);
	x_->setValue(o.x * 100.0);
	y_->setValue(o.y * 100.0);
	visible_->setChecked(o.visible);
	loading_ = false;
	updateColorButtons();
}

void OverlayDialog::editorChanged()
{
	if (loading_ || current_ < 0 || current_ >= (int)overlays_.size())
		return;
	TextOverlay &o = overlays_[(size_t)current_];
	o.text = text_->toPlainText().toStdString();
	o.page = page_->value() - 1; // 0 ("All") -> -1
	o.font = font_->currentFont().family().toStdString();
	o.size = size_->value();
	o.bold = bold_->isChecked();
	o.italic = italic_->isChecked();
	o.underline = underline_->isChecked();
	o.background = background_->isChecked();
	o.x = x_->value() / 100.0;
	o.y = y_->value() / 100.0;
	o.visible = visible_->isChecked();
	if (QListWidgetItem *item = list_->item(current_))
		item->setText(itemLabel(o));
	updateColorButtons();
	scheduleApply();
}

void OverlayDialog::addOverlay()
{
	TextOverlay o;
	o.text = T("Overlay.DefaultText").toStdString();
	o.font = QFont().family().toStdString();
	obs_source_t *src = obs_weak_source_get_source(weak_);
	if (OfficeSource *os = office_source_from(src))
		o.page = os->current_index(); // start on the page being shown
	obs_source_release(src);
	overlays_.push_back(o);
	reloadList();
	list_->setCurrentRow((int)overlays_.size() - 1);
	scheduleApply();
	text_->setFocus();
	text_->selectAll();
}

void OverlayDialog::removeOverlay()
{
	const int row = list_->currentRow();
	if (row < 0 || row >= (int)overlays_.size())
		return;
	overlays_.erase(overlays_.begin() + row);
	reloadList();
	loadEditor(list_->currentRow());
	scheduleApply();
}

void OverlayDialog::pickColor(bool background)
{
	if (current_ < 0 || current_ >= (int)overlays_.size())
		return;
	TextOverlay &o = overlays_[(size_t)current_];
	uint32_t &target = background ? o.bg_color : o.color;
	const QColor c = QColorDialog::getColor(QColor::fromRgba(target), this, T("Overlay.PickColor"),
						QColorDialog::ShowAlphaChannel);
	if (!c.isValid())
		return;
	target = c.rgba();
	updateColorButtons();
	scheduleApply();
}

void OverlayDialog::scheduleApply()
{
	applyTimer_->start();
}

void OverlayDialog::apply()
{
	applyTimer_->stop();
	obs_source_t *src = obs_weak_source_get_source(weak_);
	if (OfficeSource *os = office_source_from(src))
		os->set_overlays(overlays_);
	obs_source_release(src);
}

} // namespace oos
