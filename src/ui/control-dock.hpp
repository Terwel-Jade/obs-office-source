// "Document Control" dock: pick a document source, step through it, and see
// the current and next page. Works whether or not the source is on
// Program/Preview, because it talks to the source directly.
#pragma once

#include <obs.h>

#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QTimer;

namespace oos {

class ControlDock : public QWidget {
	Q_OBJECT

public:
	explicit ControlDock(QWidget *parent = nullptr);
	~ControlDock() override;

public slots:
	void refreshSourceList();
	void refreshPreviews();

private slots:
	void onSourceSelected(int index);

private:
	obs_source_t *selectedSource() const; // strong ref, caller releases
	void connectSignals(obs_source_t *source);
	void disconnectSignals();
	void callProc(const char *name);
	void setPreview(QLabel *label, obs_source_t *source, int index);
	bool eventFilter(QObject *watched, QEvent *event) override;
	template<typename F> void withSource(F fn);

	static void onSlideChanged(void *data, calldata_t *cd);

	QComboBox *sourceCombo_;
	QLabel *currentView_;
	QLabel *nextView_;
	QLabel *pageLabel_;
	QPushButton *firstButton_;
	QPushButton *prevButton_;
	QPushButton *nextButton_;
	QPushButton *lastButton_;
	QWidget *scrollRow_;
	QPushButton *scrollUpButton_;
	QPushButton *scrollDownButton_;
	QPushButton *zoomOutButton_;
	QPushButton *zoomInButton_;
	QLabel *zoomLabel_;
	QTimer *timer_;
	obs_weak_source_t *weakSource_ = nullptr;
};

void create_control_dock();
void destroy_control_dock();

} // namespace oos
