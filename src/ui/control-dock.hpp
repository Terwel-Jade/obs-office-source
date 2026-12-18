// "Document Control" dock: pick a document source, step through it, and see
// the current and next page. Works whether or not the source is on
// Program/Preview, because it talks to the source directly.
#pragma once

#include <obs.h>

#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;
class QTimer;

namespace oos {

class ControlDock : public QWidget {
	Q_OBJECT

public:
	explicit ControlDock(QWidget *parent = nullptr);
	~ControlDock() override;
	void detach(); // stop polling and drop source references (OBS is exiting)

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
	void refreshSlideControls(class OfficeSource *os);
	void applySlideTransition();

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
	// Per-slide transition ("into this slide") and embedded media controls.
	QWidget *transitionRow_;
	QComboBox *slideTransitionCombo_;
	QSpinBox *slideTransitionMs_;
	QWidget *mediaRow_;
	QLabel *mediaLabel_;
	QPushButton *mediaPlayPauseButton_;
	QPushButton *mediaRestartButton_;
	QPushButton *thumbsButton_;
	QPushButton *overlaysButton_;
	QPushButton *overlaysToggle_;
	int shownSlide_ = -1;
	bool updatingSlideControls_ = false;
	QTimer *timer_;
	obs_weak_source_t *weakSource_ = nullptr;
};

void create_control_dock();
void shutdown_control_dock(); // on OBS exit

} // namespace oos
