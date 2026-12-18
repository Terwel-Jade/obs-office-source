// "All slides" window: a grid of numbered thumbnails for every page of a
// document source, like PowerPoint's slide sorter. Click selects,
// double-click (or Enter) switches the source to that slide/page.
#pragma once

#include <obs.h>

#include <QWidget>

#include <vector>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QSlider;
class QTimer;

namespace oos {

class ThumbnailWindow : public QWidget {
	Q_OBJECT

public:
	ThumbnailWindow(obs_source_t *source, QWidget *parent = nullptr);
	~ThumbnailWindow() override;

	// Opens (or raises) the window for this source.
	static void showFor(obs_source_t *source, QWidget *parent);

private:
	void refresh();
	void rebuild(int count);
	void activate(QListWidgetItem *item);
	void applyIconSize();
	bool eventFilter(QObject *watched, QEvent *event) override;

	obs_weak_source_t *weak_ = nullptr;
	QLabel *header_;
	QListWidget *list_;
	QSlider *sizeSlider_;
	QTimer *timer_;
	std::vector<bool> loaded_;
	uint64_t docGen_ = 0;
	int current_ = -1;
};

} // namespace oos
