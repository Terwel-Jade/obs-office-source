#include "ui/progress-toast.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>

#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMetaObject>
#include <QPointer>
#include <QProgressBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <functional>
#include <map>

namespace oos {

namespace {

constexpr int kShowDelayMs = 500; // cached files open faster than this
constexpr int kWidth = 340;
constexpr int kMargin = 16;
constexpr int kGap = 8;

void run_on_ui_thread(std::function<void()> fn)
{
	if (!qApp)
		return;
	QMetaObject::invokeMethod(qApp, std::move(fn), Qt::QueuedConnection);
}

QString tr_text(const char *key)
{
	return QString::fromUtf8(obs_module_text(key));
}

class ProgressToast : public QFrame {
public:
	explicit ProgressToast(QWidget *parent, const QString &file)
		: QFrame(parent, Qt::Tool | Qt::FramelessWindowHint)
	{
		setAttribute(Qt::WA_ShowWithoutActivating);
		setAttribute(Qt::WA_DeleteOnClose);
		setFrameShape(QFrame::StyledPanel);
		setFixedWidth(kWidth);

		title_ = new QLabel(tr_text("Progress.Loading").arg(QFileInfo(file).fileName()), this);
		title_->setWordWrap(true);
		QFont f = title_->font();
		f.setBold(true);
		title_->setFont(f);

		auto *close = new QToolButton(this);
		close->setText(QStringLiteral("\u2715"));
		close->setAutoRaise(true);
		close->setToolTip(tr_text("Progress.Hide"));
		connect(close, &QToolButton::clicked, this, [this]() {
			dismissed_ = true;
			hide();
		});

		step_ = new QLabel(tr_text("Progress.Starting"), this);
		step_->setWordWrap(true);
		bar_ = new QProgressBar(this);
		bar_->setRange(0, 0); // busy until a step reports a percentage
		bar_->setTextVisible(false);
		elapsed_label_ = new QLabel(this);
		elapsed_label_->setAlignment(Qt::AlignRight);

		auto *top = new QHBoxLayout();
		top->addWidget(title_, 1);
		top->addWidget(close, 0, Qt::AlignTop);
		auto *col = new QVBoxLayout(this);
		col->setContentsMargins(12, 10, 12, 10);
		col->addLayout(top);
		col->addWidget(step_);
		col->addWidget(bar_);
		col->addWidget(elapsed_label_);

		clock_.start();
		tick_ = new QTimer(this);
		tick_->setInterval(1000);
		connect(tick_, &QTimer::timeout, this, [this]() { refresh(); });
		tick_->start();
		QTimer::singleShot(kShowDelayMs, this, [this]() {
			if (!dismissed_) {
				refresh();
				show();
				reposition_all();
			}
		});
	}

	void set_step(const QString &step, int percent)
	{
		step_->setText(step);
		if (percent < 0) {
			bar_->setRange(0, 0);
		} else {
			bar_->setRange(0, 100);
			bar_->setValue(std::min(100, percent));
		}
	}

	static std::map<uintptr_t, QPointer<ProgressToast>> &all()
	{
		static std::map<uintptr_t, QPointer<ProgressToast>> toasts;
		return toasts;
	}

	// Stack visible toasts upwards from the bottom-right corner of OBS.
	static void reposition_all()
	{
		auto *main = static_cast<QWidget *>(obs_frontend_get_main_window());
		if (!main)
			return;
		const QRect area = main->geometry();
		int bottom = area.bottom() - kMargin;
		for (auto &entry : all()) {
			ProgressToast *t = entry.second.data();
			if (!t || !t->isVisible())
				continue;
			t->adjustSize();
			const QSize sz = t->size();
			t->move(area.right() - kMargin - sz.width(), bottom - sz.height());
			bottom -= sz.height() + kGap;
		}
	}

private:
	void refresh()
	{
		const qint64 s = clock_.elapsed() / 1000;
		const QString secs = QString::number(s % 60).rightJustified(2, QLatin1Char('0'));
		elapsed_label_->setText(tr_text("Progress.Elapsed").arg(s / 60).arg(secs));
		if (isVisible())
			reposition_all();
	}

	QLabel *title_ = nullptr;
	QLabel *step_ = nullptr;
	QLabel *elapsed_label_ = nullptr;
	QProgressBar *bar_ = nullptr;
	QTimer *tick_ = nullptr;
	QElapsedTimer clock_;
	bool dismissed_ = false;
};

} // namespace

void progress_begin(uintptr_t key, const std::string &file_path)
{
	run_on_ui_thread([key, file_path]() {
		auto &toasts = ProgressToast::all();
		auto it = toasts.find(key);
		if (it != toasts.end() && it->second)
			it->second->close();
		auto *main = static_cast<QWidget *>(obs_frontend_get_main_window());
		toasts[key] = new ProgressToast(main, QString::fromStdString(file_path));
	});
}

void progress_update(uintptr_t key, const std::string &step, int percent)
{
	run_on_ui_thread([key, step, percent]() {
		auto &toasts = ProgressToast::all();
		auto it = toasts.find(key);
		if (it != toasts.end() && it->second)
			it->second->set_step(QString::fromStdString(step), percent);
	});
}

void progress_end(uintptr_t key)
{
	run_on_ui_thread([key]() {
		auto &toasts = ProgressToast::all();
		auto it = toasts.find(key);
		if (it == toasts.end())
			return;
		if (it->second)
			it->second->close();
		toasts.erase(it);
		ProgressToast::reposition_all();
	});
}

} // namespace oos
