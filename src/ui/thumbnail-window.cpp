#include "ui/thumbnail-window.hpp"

#include "office-source.hpp"
#include "source-registry.hpp"

#include <obs-module.h>

#include <QApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QPainter>
#include <QPixmap>
#include <QSlider>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <map>

namespace oos {

static QString T(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

// One window per source, so the button raises it instead of stacking copies.
static std::map<obs_weak_source_t *, ThumbnailWindow *> g_windows;

static const QColor kCurrentColor(255, 140, 40); // frame + tag on the slide that is live

// Draws the normal item, then a thick frame around the live slide's picture
// and a "Live" tag in its corner, so it stands out even while another slide
// is selected.
class CurrentSlideDelegate : public QStyledItemDelegate {
public:
	CurrentSlideDelegate(const int *current, QObject *parent) : QStyledItemDelegate(parent), current_(current) {}

	void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
	{
		QStyledItemDelegate::paint(p, option, index);
		if (index.row() != *current_)
			return;

		QStyleOptionViewItem opt(option);
		initStyleOption(&opt, index);
		const QWidget *w = opt.widget;
		QStyle *style = w ? w->style() : QApplication::style();
		QRect frame = style->subElementRect(QStyle::SE_ItemViewItemDecoration, &opt, w);
		frame.adjust(-3, -3, 3, 3);

		p->save();
		p->setRenderHint(QPainter::Antialiasing);
		QPen pen(kCurrentColor);
		pen.setWidth(4);
		p->setPen(pen);
		p->setBrush(Qt::NoBrush);
		p->drawRoundedRect(frame, 4, 4);

		const QString tag = QString::fromUtf8(obs_module_text("Thumbs.Live"));
		QFont f = option.font;
		f.setBold(true);
		p->setFont(f);
		const QFontMetrics fm(f);
		QRect badge(frame.x() + 6, frame.y() + 6, fm.horizontalAdvance(tag) + 12, fm.height() + 4);
		p->setPen(Qt::NoPen);
		p->setBrush(kCurrentColor);
		p->drawRoundedRect(badge, 3, 3);
		p->setPen(QColor(0, 0, 0));
		p->drawText(badge, Qt::AlignCenter, tag);
		p->restore();
	}

private:
	const int *current_;
};

static QPixmap blank_thumb()
{
	QPixmap pm((int)OfficeSource::kThumbWidth, (int)OfficeSource::kThumbHeight);
	pm.fill(QColor(30, 30, 30));
	return pm;
}

static QPixmap make_thumb(const PageImage &img)
{
	QPixmap pm = blank_thumb();
	QImage qimg(img.bgra.data(), (int)img.width, (int)img.height, (int)img.width * 4,
		    QImage::Format_ARGB32_Premultiplied);
	QPainter p(&pm);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	const int x = ((int)OfficeSource::kThumbWidth - (int)img.width) / 2;
	const int y = ((int)OfficeSource::kThumbHeight - (int)img.height) / 2;
	p.drawImage(x, y, qimg);
	return pm;
}

void ThumbnailWindow::showFor(obs_source_t *source, QWidget *parent)
{
	if (!office_source_from(source))
		return;
	for (auto &kv : g_windows) {
		if (obs_weak_source_references_source(kv.first, source)) {
			kv.second->showNormal();
			kv.second->raise();
			kv.second->activateWindow();
			return;
		}
	}
	auto *w = new ThumbnailWindow(source, parent);
	w->show();
}

ThumbnailWindow::ThumbnailWindow(obs_source_t *source, QWidget *parent) : QWidget(parent, Qt::Window)
{
	setAttribute(Qt::WA_DeleteOnClose);
	weak_ = obs_source_get_weak_source(source);
	g_windows[weak_] = this;
	setWindowTitle(T("Thumbs.Title").arg(QString::fromUtf8(obs_source_get_name(source))));

	header_ = new QLabel;
	sizeSlider_ = new QSlider(Qt::Horizontal);
	sizeSlider_->setRange(80, 400);
	sizeSlider_->setValue(200);
	sizeSlider_->setMaximumWidth(200);
	sizeSlider_->setToolTip(T("Thumbs.Size"));

	list_ = new QListWidget;
	list_->setViewMode(QListView::IconMode);
	list_->setResizeMode(QListView::Adjust);
	list_->setMovement(QListView::Static);
	list_->setUniformItemSizes(true);
	list_->setSelectionMode(QAbstractItemView::SingleSelection);
	list_->setWordWrap(false);
	list_->setSpacing(8);
	list_->setStyleSheet("QListWidget { background: #0b0b0b; color: #ddd; }"
			     "QListWidget::item:selected { background: #3a6ea5; color: #fff; }");
	list_->setItemDelegate(new CurrentSlideDelegate(&current_, list_));
	list_->installEventFilter(this);

	auto *top = new QHBoxLayout;
	top->addWidget(header_, 1);
	top->addWidget(new QLabel(T("Thumbs.Size")));
	top->addWidget(sizeSlider_);
	auto *hint = new QLabel(T("Thumbs.Hint"));
	hint->setStyleSheet("color: #999;");

	auto *layout = new QVBoxLayout(this);
	layout->addLayout(top);
	layout->addWidget(list_, 1);
	layout->addWidget(hint);

	connect(list_, &QListWidget::itemDoubleClicked, this, &ThumbnailWindow::activate);
	connect(sizeSlider_, &QSlider::valueChanged, this, &ThumbnailWindow::applyIconSize);

	timer_ = new QTimer(this);
	timer_->setInterval(300);
	connect(timer_, &QTimer::timeout, this, &ThumbnailWindow::refresh);
	timer_->start();

	applyIconSize();
	resize(1100, 700);
	refresh();
}

ThumbnailWindow::~ThumbnailWindow()
{
	g_windows.erase(weak_);
	obs_weak_source_release(weak_);
}

void ThumbnailWindow::applyIconSize()
{
	const int w = sizeSlider_->value();
	const int h = w * (int)OfficeSource::kThumbHeight / (int)OfficeSource::kThumbWidth;
	list_->setIconSize(QSize(w, h));
	list_->setGridSize(QSize(w + 24, h + 34));
}

bool ThumbnailWindow::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == list_ && event->type() == QEvent::KeyPress) {
		const int key = static_cast<QKeyEvent *>(event)->key();
		if (key == Qt::Key_Return || key == Qt::Key_Enter) {
			activate(list_->currentItem());
			return true;
		}
	}
	return QWidget::eventFilter(watched, event);
}

void ThumbnailWindow::activate(QListWidgetItem *item)
{
	if (!item)
		return;
	const int index = item->data(Qt::UserRole).toInt();
	obs_source_t *src = obs_weak_source_get_source(weak_);
	if (OfficeSource *os = office_source_from(src))
		os->go_to(index);
	obs_source_release(src);
	refresh();
}

void ThumbnailWindow::rebuild(int count)
{
	list_->clear();
	loaded_.assign((size_t)std::max(0, count), false);
	const QIcon blank(blank_thumb());
	for (int i = 0; i < count; ++i) {
		auto *item = new QListWidgetItem(blank, QString::number(i + 1));
		item->setData(Qt::UserRole, i);
		item->setTextAlignment(Qt::AlignHCenter | Qt::AlignTop);
		list_->addItem(item);
	}
	current_ = -1;
}

void ThumbnailWindow::refresh()
{
	obs_source_t *src = obs_weak_source_get_source(weak_);
	OfficeSource *os = office_source_from(src);
	if (!os) {
		obs_source_release(src);
		close(); // source was removed
		return;
	}
	setWindowTitle(T("Thumbs.Title").arg(QString::fromUtf8(obs_source_get_name(src))));

	const int count = os->page_count();
	const uint64_t gen = os->document_generation();
	if (gen != docGen_ || count != list_->count()) {
		docGen_ = gen;
		rebuild(count);
	}

	// Fill in thumbnails as the background renders finish (a few per tick
	// keeps the UI smooth on long decks).
	int added = 0;
	for (int i = 0; i < count && added < 12; ++i) {
		if (loaded_[(size_t)i])
			continue;
		PageImage img;
		if (os->copy_thumbnail(i, img) && !img.empty()) {
			list_->item(i)->setIcon(QIcon(make_thumb(img)));
			loaded_[(size_t)i] = true;
			++added;
		}
	}

	const int cur = os->current_index();
	if (cur != current_) {
		const int old = current_;
		current_ = cur;
		if (old >= 0 && old < list_->count())
			list_->update(list_->model()->index(old, 0));
		if (cur >= 0 && cur < list_->count()) {
			list_->update(list_->model()->index(cur, 0));
			list_->scrollToItem(list_->item(cur));
		}
	}
	header_->setText(count > 0 ? T("Thumbs.Header").arg(cur + 1).arg(count) : T("Thumbs.Empty"));
	obs_source_release(src);
}

} // namespace oos
