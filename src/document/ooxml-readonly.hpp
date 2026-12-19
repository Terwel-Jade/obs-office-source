// Opens Office files read-only without the "password to modify" prompt.
//
// A "password to modify" (and "read-only recommended") only asks the reader
// not to change the file: the content is not encrypted, and Office offers a
// "Read Only" button that opens it without any password. Windows Office takes
// a read-only flag from automation and skips that prompt; PowerPoint for Mac's
// scripting has no such flag and shows the prompt instead. So, before an
// export, the plugin removes that marker from its own private, temporary copy
// (never from the user's file), which gives the same result as clicking
// "Read Only". Files with an open password (encrypted) are not touched: those
// still need the user's own password.
#pragma once

#include <string>

namespace oos {

// path: UTF-8 path of the private copy (.pptx/.ppsx/.docx/.xlsx/.xlsm).
// Returns true when a marker was found and removed. On failure the copy is
// left as it was and error says why.
bool strip_modify_protection(const std::string &path, std::string &error);

} // namespace oos
