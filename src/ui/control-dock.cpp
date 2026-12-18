#include "ui/control-dock.hpp"

#include "office-source.hpp"
#include "source-registry.hpp"
#include "ui/overlay-dialog.hpp"
#include "ui/thumbnail-window.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <QApplication>
#include <QComboBox>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

namespace oos {

static const char *kDockId = "obs-office-source-control";
static ControlDock *g_dock = nullptr;

static QLabel *make_preview_label()
{
	auto *label = new QLabel;
	label->setMinimumSize(160, 90);
	label->setAlignment(Qt::AlignCenter);
	label->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	label->setStyleSheet("QLabel { background: #111; color: #888; }");
	return label;
}

ControlDock::ControlDock(QWidget *parent) : QWidget(parent)
{
	sourceCombo_ = new QComboBox;
	currentView_ = make_preview_label();
	nextView_ = make_preview_label();
	pageLabel_ = new QLabel("-");
	pageLabel_->setAlignment(Qt::AlignCenter);

	firstButton_ = new QPushButton("|<");
	prevButton_ = new QPushButton(QString::fromUtf8(obs_module_text("Dock.Prev")));
	nextButton_ = new QPushButton(QString::fromUtf8(obs_module_text("Dock.Next")));
	lastButton_ = new QPushButton(">|");

	auto *previews = new QHBoxLayout;
	auto *curCol = new QVBoxLayout;
	curCol->addWidget(new QLabel(QString::fromUtf8(obs_module_text("Dock.Current"))));
	curCol->addWidget(currentView_, 1);
	auto *nextCol = new QVBoxLayout;
	nextCol->addWidget(new QLabel(QString::fromUtf8(obs_module_text("Dock.NextSlide"))));
	nextCol->addWidget(nextView_, 1);
	previews->addLayout(curCol, 3);
	previews->addLayout(nextCol, 2);

	auto *buttons = new QHBoxLayout;
	buttons->addWidget(firstButton_);
	buttons->addWidget(prevButton_, 1);
	buttons->addWidget(pageLabel_);
	buttons->addWidget(nextButton_, 1);
	buttons->addWidget(lastButton_);

	// Scroll-mode controls (shown only when the source is scrolling).
	scrollRow_ = new QWidget;
	scrollUpButton_ = new QPushButton(QString::fromUtf8(obs_module_text("Dock.ScrollUp")));
	scrollDownButton_ = new QPushButton(QString::fromUtf8(obs_module_text("Dock.ScrollDown")));
	zoomOutButton_ = new QPushButton("-");
	zoomOutButton_->setToolTip(QString::fromUtf8(obs_module_text("Dock.ZoomOut")));
	zoomInButton_ = new QPushButton("+");
	zoomInButton_->setToolTip(QString::fromUtf8(obs_module_text("Dock.ZoomIn")));
	zoomLabel_ = new QLabel("100%");
	zoomLabel_->setAlignment(Qt::AlignCenter);
	zoomLabel_->setMinimumWidth(48);
	auto *scrollLayout = new QHBoxLayout(scrollRow_);
	scrollLayout->setContentsMargins(0, 0, 0, 0);
	scrollLayout->addWidget(scrollUpButton_, 1);
	scrollLayout->addWidget(scrollDownButton_, 1);
	scrollLayout->addSpacing(8);
	scrollLayout->addWidget(zoomOutButton_);
	scrollLayout->addWidget(zoomLabel_);
	scrollLayout->addWidget(zoomInButton_);
	scrollRow_->setVisible(false);
	currentView_->setToolTip(QString::fromUtf8(obs_module_text("Dock.ScrollHint")));
	currentView_->installEventFilter(this);

	// Transition into the current slide: Default follows the source setting.
	transitionRow_ = new QWidget;
	slideTransitionCombo_ = new QComboBox;
	slideTransitionCombo_->addItem(QString::fromUtf8(obs_module_text("Dock.TransitionDefault")), "default");
	slideTransitionCombo_->addItem(QString::fromUtf8(obs_module_text("Transition.Cut")), "cut");
	slideTransitionCombo_->addItem(QString::fromUtf8(obs_module_text("Transition.Fade")), "fade");
	slideTransitionCombo_->addItem(QString::fromUtf8(obs_module_text("Transition.FadeToBlack")), "fade_to_black");
	slideTransitionCombo_->setToolTip(QString::fromUtf8(obs_module_text("Dock.SlideTransition.Help")));
	slideTransitionMs_ = new QSpinBox;
	slideTransitionMs_->setRange(0, 10000);
	slideTransitionMs_->setSingleStep(50);
	slideTransitionMs_->setSuffix(" ms");
	auto *transitionLayout = new QHBoxLayout(transitionRow_);
	transitionLayout->setContentsMargins(0, 0, 0, 0);
	transitionLayout->addWidget(new QLabel(QString::fromUtf8(obs_module_text("Dock.SlideTransition"))));
	transitionLayout->addWidget(slideTransitionCombo_, 1);
	transitionLayout->addWidget(slideTransitionMs_);
	transitionRow_->setVisible(false);

	// Embedded video/audio on the current slide.
	mediaRow_ = new QWidget;
	mediaLabel_ = new QLabel;
	mediaPlayPauseButton_ = new QPushButton(QString::fromUtf8(obs_module_text("Dock.MediaPlayPause")));
	mediaRestartButton_ = new QPushButton(QString::fromUtf8(obs_module_text("Dock.MediaRestart")));
	auto *mediaLayout = new QHBoxLayout(mediaRow_);
	mediaLayout->setContentsMargins(0, 0, 0, 0);
	mediaLayout->addWidget(mediaLabel_, 1);
	mediaLayout->addWidget(mediaPlayPauseButton_);
	mediaLayout->addWidget(mediaRestartButton_);
	mediaRow_->setVisible(false);

	// Light text overlays.
	overlaysButton_ = new QPushButton(QString::fromUtf8(obs_module_text("Dock.Overlays")));
	overlaysToggle_ = new QPushButton(QString::fromUtf8(obs_module_text("Dock.OverlaysHide")));
	overlaysToggle_->setCheckable(true);
	thumbsButton_ = new QPushButton(QString::fromUtf8(obs_module_text("Dock.AllSlides")));
	thumbsButton_->setToolTip(QString::fromUtf8(obs_module_text("Dock.AllSlides.Help")));
	auto *overlayRow = new QHBoxLayout;
	overlayRow->addWidget(thumbsButton_, 1);
	overlayRow->addWidget(overlaysButton_, 1);
	overlayRow->addWidget(overlaysToggle_);

	auto *layout = new QVBoxLayout(this);
	layout->addWidget(sourceCombo_);
	layout->addLayout(previews, 1);
	layout->addLayout(buttons);
	layout->addWidget(scrollRow_);
	layout->addWidget(transitionRow_);
	layout->addWidget(mediaRow_);
	layout->addLayout(overlayRow);

	connect(overlaysButton_, &QPushButton::clicked, this, [this]() {
		obs_source_t *s = selectedSource();
		if (office_source_from(s)) {
			auto *dlg = new OverlayDialog(s, window());
			dlg->show();
		}
		obs_source_release(s);
	});
	connect(thumbsButton_, &QPushButton::clicked, this, [this]() {
		obs_source_t *s = selectedSource();
		ThumbnailWindow::showFor(s, window());
		obs_source_release(s);
	});
	connect(overlaysToggle_, &QPushButton::clicked, this, [this]() {
		withSource([](OfficeSource *os) { os->toggle_overlays(); });
		refreshPreviews();
	});

	connect(slideTransitionCombo_, &QComboBox::currentIndexChanged, this, [this](int) { applySlideTransition(); });
	connect(slideTransitionMs_, &QSpinBox::editingFinished, this, [this]() { applySlideTransition(); });
	connect(mediaPlayPauseButton_, &QPushButton::clicked, this,
		[this]() { withSource([](OfficeSource *os) { os->media_toggle_pause(); }); });
	connect(mediaRestartButton_, &QPushButton::clicked, this,
		[this]() { withSource([](OfficeSource *os) { os->media_restart_current(); }); });

	connect(scrollUpButton_, &QPushButton::clicked, this, [this]() {
		withSource([](OfficeSource *os) { os->scroll_screens(-0.5); });
	});
	connect(scrollDownButton_, &QPushButton::clicked, this, [this]() {
		withSource([](OfficeSource *os) { os->scroll_screens(0.5); });
	});
	connect(zoomOutButton_, &QPushButton::clicked, this, [this]() {
		withSource([](OfficeSource *os) { os->zoom_by(-10); });
		refreshPreviews();
	});
	connect(zoomInButton_, &QPushButton::clicked, this, [this]() {
		withSource([](OfficeSource *os) { os->zoom_by(10); });
		refreshPreviews();
	});

	connect(sourceCombo_, &QComboBox::currentIndexChanged, this, &ControlDock::onSourceSelected);
	connect(prevButton_, &QPushButton::clicked, this, [this]() { callProc("prev"); });
	connect(nextButton_, &QPushButton::clicked, this, [this]() { callProc("next"); });
	connect(firstButton_, &QPushButton::clicked, this, [this]() {
		obs_source_t *s = selectedSource();
		if (OfficeSource *os = office_source_from(s))
			os->first();
		obs_source_release(s);
	});
	connect(lastButton_, &QPushButton::clicked, this, [this]() {
		obs_source_t *s = selectedSource();
		if (OfficeSource *os = office_source_from(s))
			os->last();
		obs_source_release(s);
	});

	// Sources come and go with scene collections; a cheap poll keeps the list
	// and previews current (pages render asynchronously).
	timer_ = new QTimer(this);
	timer_->setInterval(1000);
	connect(timer_, &QTimer::timeout, this, [this]() {
		refreshSourceList();
		refreshPreviews();
	});
	timer_->start();

	refreshSourceList();
}

ControlDock::~ControlDock()
{
	disconnectSignals();
}

template<typename F> void ControlDock::withSource(F fn)
{
	obs_source_t *s = selectedSource();
	if (OfficeSource *os = office_source_from(s))
		fn(os);
	obs_source_release(s);
}

bool ControlDock::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == currentView_ && event->type() == QEvent::Wheel) {
		const int dy = static_cast<QWheelEvent *>(event)->angleDelta().y();
		withSource([dy](OfficeSource *os) {
			if (os->scroll_mode())
				os->scroll_steps(-(double)dy / 120.0);
			else if (dy < 0)
				os->next();
			else if (dy > 0)
				os->prev();
		});
		return true;
	}
	return QWidget::eventFilter(watched, event);
}

obs_source_t *ControlDock::selectedSource() const
{
	return weakSource_ ? obs_weak_source_get_source(weakSource_) : nullptr;
}

void ControlDock::refreshSourceList()
{
	std::vector<std::string> names = list_office_source_names();

	QStringList wanted;
	for (const auto &n : names)
		wanted << QString::fromStdString(n);
	QStringList have;
	for (int i = 0; i < sourceCombo_->count(); ++i)
		have << sourceCombo_->itemText(i);
	if (wanted == have)
		return;

	const QString current = sourceCombo_->currentText();
	sourceCombo_->blockSignals(true);
	sourceCombo_->clear();
	sourceCombo_->addItems(wanted);
	int idx = wanted.indexOf(current);
	sourceCombo_->setCurrentIndex(idx >= 0 ? idx : (wanted.isEmpty() ? -1 : 0));
	sourceCombo_->blockSignals(false);
	onSourceSelected(sourceCombo_->currentIndex());
}

void ControlDock::onSourceSelected(int index)
{
	disconnectSignals();
	if (index >= 0) {
		const QByteArray name = sourceCombo_->itemText(index).toUtf8();
		obs_source_t *source = obs_get_source_by_name(name.constData());
		if (source && is_office_source(source)) {
			weakSource_ = obs_source_get_weak_source(source);
			connectSignals(source);
		}
		obs_source_release(source);
	}
	refreshPreviews();
}

void ControlDock::connectSignals(obs_source_t *source)
{
	signal_handler_connect(obs_source_get_signal_handler(source), "slide_changed", &ControlDock::onSlideChanged,
			       this);
}

void ControlDock::disconnectSignals()
{
	if (!weakSource_)
		return;
	if (obs_source_t *source = obs_weak_source_get_source(weakSource_)) {
		signal_handler_disconnect(obs_source_get_signal_handler(source), "slide_changed",
					  &ControlDock::onSlideChanged, this);
		obs_source_release(source);
	}
	obs_weak_source_release(weakSource_);
	weakSource_ = nullptr;
}

void ControlDock::onSlideChanged(void *data, calldata_t *)
{
	// Called on whichever thread changed the slide.
	QMetaObject::invokeMethod(static_cast<ControlDock *>(data), "refreshPreviews", Qt::QueuedConnection);
}

void ControlDock::callProc(const char *name)
{
	obs_source_t *source = selectedSource();
	if (!source)
		return;
	calldata_t cd;
	calldata_init(&cd);
	proc_handler_call(obs_source_get_proc_handler(source), name, &cd);
	calldata_free(&cd);
	obs_source_release(source);
}

void ControlDock::setPreview(QLabel *label, obs_source_t *source, int index)
{
	OfficeSource *os = office_source_from(source);
	if (!os || index < 0 || index >= os->page_count()) {
		label->setPixmap(QPixmap());
		label->setText(index >= 0 && os ? QString::fromUtf8(obs_module_text("Dock.End")) : QString());
		return;
	}
	PageImage img;
	if (!os->copy_page_image(index, img)) {
		label->setPixmap(QPixmap());
		label->setText("...");
		return;
	}
	// BGRA in memory == ARGB32 on little-endian (Windows x64, Apple Silicon/Intel).
	QImage qimg(img.bgra.data(), (int)img.width, (int)img.height, (int)img.width * 4,
		    QImage::Format_ARGB32_Premultiplied);
	label->setPixmap(QPixmap::fromImage(
		qimg.scaled(label->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation).copy()));
}

void ControlDock::refreshPreviews()
{
	obs_source_t *source = selectedSource();
	OfficeSource *os = office_source_from(source);
	const bool ok = os != nullptr;
	for (QPushButton *b : {firstButton_, prevButton_, nextButton_, lastButton_})
		b->setEnabled(ok && os->page_count() > 0);
	overlaysButton_->setEnabled(ok);
	thumbsButton_->setEnabled(ok && os->page_count() > 0);
	overlaysToggle_->setEnabled(ok);
	overlaysToggle_->setChecked(ok && os->overlays_hidden());
	scrollRow_->setVisible(ok && os->scroll_mode());
	if (ok)
		zoomLabel_->setText(QString("%1%").arg(os->zoom_percent()));
	refreshSlideControls(ok ? os : nullptr);

	if (!ok) {
		pageLabel_->setText("-");
		currentView_->setPixmap(QPixmap());
		nextView_->setPixmap(QPixmap());
		currentView_->setText(QString::fromUtf8(obs_module_text("Dock.NoSource")));
		nextView_->setText(QString());
		obs_source_release(source);
		return;
	}

	const int idx = os->current_index();
	const int count = os->page_count();
	pageLabel_->setText(count > 0 ? QString("%1 / %2").arg(idx + 1).arg(count) : QString("-"));
	setPreview(currentView_, source, idx);
	setPreview(nextView_, source, idx + 1);
	obs_source_release(source);
}

void create_control_dock()
{
	if (g_dock)
		return;
	auto *main = static_cast<QWidget *>(obs_frontend_get_main_window());
	g_dock = new ControlDock(main);
	// obs_frontend_add_dock_by_id needs OBS 30.0+. Called from obs_module_load,
	// before OBS restores the saved dock layout, so the dock keeps its place.
	if (!obs_frontend_add_dock_by_id(kDockId, obs_module_text("Dock.Title"), g_dock)) {
		delete g_dock;
		g_dock = nullptr;
	}
}

void shutdown_control_dock()
{
	// Close the overlay editors and thumbnail windows while OBS is still up
	// (they hold weak references to sources).
	for (QWidget *w : QApplication::topLevelWidgets()) {
		if (qobject_cast<OverlayDialog *>(w) || qobject_cast<ThumbnailWindow *>(w))
			delete w;
	}
	// The dock itself stays registered so OBS saves (and next time restores)
	// its place and visibility; OBS deletes the widget with the main window.
	// Only drop everything that refers to sources.
	if (g_dock)
		g_dock->detach();
}

void ControlDock::detach()
{
	timer_->stop();
	disconnectSignals();
}

} // namespace oos

namespace oos {

void ControlDock::refreshSlideControls(OfficeSource *os)
{
	const bool paged = os && !os->scroll_mode() && os->page_count() > 0;
	const int idx = os ? os->current_index() : -1;

	transitionRow_->setVisible(paged && os->supports_transitions());
	if (paged && !(slideTransitionMs_->hasFocus() && idx == shownSlide_)) {
		TransitionSpec spec;
		const bool custom = os->get_slide_transition(idx, spec);
		if (!custom)
			spec = os->default_transition();
		updatingSlideControls_ = true;
		int ci = 0;
		if (custom) {
			const int found = slideTransitionCombo_->findData(QString(transition_to_string(spec.type)));
			ci = found >= 0 ? found : 0;
		}
		slideTransitionCombo_->setCurrentIndex(ci);
		slideTransitionMs_->setValue((int)spec.duration_ms);
		slideTransitionMs_->setEnabled(custom && spec.type != TransitionType::Cut);
		updatingSlideControls_ = false;
	}
	shownSlide_ = idx;

	const int media = paged ? os->media_count(idx) : 0;
	mediaRow_->setVisible(media > 0);
	if (media > 0)
		mediaLabel_->setText(QString::fromUtf8(obs_module_text("Dock.MediaCount")).arg(media));
}

void ControlDock::applySlideTransition()
{
	if (updatingSlideControls_)
		return;
	const QString type = slideTransitionCombo_->currentData().toString();
	const int ms = slideTransitionMs_->value();
	withSource([&](OfficeSource *os) {
		const int idx = os->current_index();
		if (type == "default") {
			os->set_slide_transition(idx, nullptr);
		} else {
			TransitionSpec spec;
			spec.type = transition_from_string(type.toUtf8().constData());
			spec.duration_ms = (uint32_t)ms;
			os->set_slide_transition(idx, &spec);
		}
		refreshSlideControls(os);
	});
}

} // namespace oos
