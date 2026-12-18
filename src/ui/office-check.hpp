#pragma once

#include <functional>
#include <string>

namespace oos {

// Shows "Microsoft <app> is not installed" in a QMessageBox on the UI
// thread. Safe to call from any thread; repeated calls for the same app are
// shown once per OBS session.
void show_missing_app_popup(const std::string &app, const std::string &file_path);

// Generic error popup for a file that could not be opened.
void show_open_error_popup(const std::string &file_path, const std::string &message);

// Asks the user for THEIR OWN password for an encrypted file (masked input
// on the UI thread). done(ok, password) runs on the UI thread; ok is false
// when the user cancels. The password is only used for standard decryption
// by Office/PDFium; there is no cracking or bypass of any kind.
void request_password(const std::string &file_path, bool wrong_password,
		      std::function<void(bool ok, const std::string &password)> done);

} // namespace oos
