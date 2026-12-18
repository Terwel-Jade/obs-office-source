#pragma once

#include <string>

namespace oos {

// Shows "Microsoft <app> is not installed" in a QMessageBox on the UI
// thread. Safe to call from any thread; repeated calls for the same app are
// shown once per OBS session.
void show_missing_app_popup(const std::string &app, const std::string &file_path);

// Generic error popup for a file that could not be opened.
void show_open_error_popup(const std::string &file_path, const std::string &message);

// TODO(P4): prompt for the user's own password for an encrypted file
// (QInputDialog, password echo mode). Standard decryption only; no
// cracking or bypass services.

} // namespace oos
