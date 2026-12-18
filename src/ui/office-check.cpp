#include "ui/office-check.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>

#include <QApplication>
#include <QMessageBox>
#include <QMetaObject>
#include <QString>
#include <QWidget>

#include <functional>
#include <mutex>
#include <set>

namespace oos {

static void run_on_ui_thread(std::function<void()> fn)
{
	if (!qApp)
		return;
	QMetaObject::invokeMethod(qApp, std::move(fn), Qt::QueuedConnection);
}

void show_missing_app_popup(const std::string &app, const std::string &file_path)
{
	static std::mutex mutex;
	static std::set<std::string> shown;
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (!shown.insert(app).second)
			return;
	}

	run_on_ui_thread([app, file_path]() {
		auto *parent = static_cast<QWidget *>(obs_frontend_get_main_window());
		QString title = QString::fromUtf8(obs_module_text("Popup.AppMissing.Title"));
		QString body = QString::fromUtf8(obs_module_text("Popup.AppMissing.Body"))
				       .arg(QString::fromStdString(app), QString::fromStdString(file_path));
		QMessageBox::warning(parent, title, body);
	});
}

void show_open_error_popup(const std::string &file_path, const std::string &message)
{
	run_on_ui_thread([file_path, message]() {
		auto *parent = static_cast<QWidget *>(obs_frontend_get_main_window());
		QString title = QString::fromUtf8(obs_module_text("Popup.OpenError.Title"));
		QString body = QString::fromUtf8(obs_module_text("Popup.OpenError.Body"))
				       .arg(QString::fromStdString(file_path), QString::fromStdString(message));
		QMessageBox::warning(parent, title, body);
	});
}

} // namespace oos
