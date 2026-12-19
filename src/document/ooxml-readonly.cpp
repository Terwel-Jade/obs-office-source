#include "document/ooxml-readonly.hpp"

#include <miniz.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace oos {

namespace {

FILE *open_utf8(const std::string &path, const char *mode)
{
#ifdef _WIN32
	auto widen = [](const char *s) {
		int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, nullptr, 0);
		std::wstring w(n > 0 ? n : 1, L'\0');
		if (n > 0)
			MultiByteToWideChar(CP_UTF8, 0, s, -1, w.data(), n);
		return w;
	};
	return _wfopen(widen(path.c_str()).c_str(), widen(mode).c_str());
#else
	return fopen(path.c_str(), mode);
#endif
}

struct Target {
	const char *part;               // zip entry
	std::vector<const char *> tags; // elements to drop
};

// Where each format keeps its "password to modify" / read-only marker.
bool target_for(const std::string &ext, Target &t)
{
	if (ext == ".pptx" || ext == ".ppsx" || ext == ".pptm" || ext == ".ppsm") {
		t = {"ppt/presentation.xml", {"p:modifyVerifier"}};
		return true;
	}
	if (ext == ".docx" || ext == ".docm") {
		t = {"word/settings.xml", {"w:writeProtection"}};
		return true;
	}
	if (ext == ".xlsx" || ext == ".xlsm") {
		t = {"xl/workbook.xml", {"fileSharing"}};
		return true;
	}
	return false;
}

// Removes every <tag .../> or <tag ...>...</tag> from xml.
bool remove_elements(std::string &xml, const char *tag)
{
	const std::string open = std::string("<") + tag;
	const std::string close = std::string("</") + tag + ">";
	bool changed = false;
	size_t pos = 0;
	while ((pos = xml.find(open, pos)) != std::string::npos) {
		const size_t after = pos + open.size();
		// Must be the whole name, not a prefix of a longer one.
		if (after < xml.size() &&
		    !(std::isspace((unsigned char)xml[after]) || xml[after] == '/' || xml[after] == '>')) {
			pos = after;
			continue;
		}
		const size_t gt = xml.find('>', after);
		if (gt == std::string::npos)
			break;
		size_t end;
		if (xml[gt - 1] == '/') {
			end = gt + 1;
		} else {
			const size_t c = xml.find(close, gt);
			if (c == std::string::npos)
				break;
			end = c + close.size();
		}
		xml.erase(pos, end - pos);
		changed = true;
	}
	return changed;
}

} // namespace

bool strip_modify_protection(const std::string &path, std::string &error)
{
	std::string ext = fs::u8path(path).extension().u8string();
	std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
	Target target;
	if (!target_for(ext, target))
		return false;

	FILE *in = open_utf8(path, "rb");
	if (!in)
		return false; // nothing to do; the export reports any real problem
	mz_zip_archive reader;
	memset(&reader, 0, sizeof(reader));
	if (!mz_zip_reader_init_cfile(&reader, in, 0, 0)) {
		fclose(in); // not a zip (e.g. encrypted): leave it alone
		return false;
	}

	// Read and edit the one part that holds the marker.
	std::string xml;
	{
		size_t size = 0;
		void *data = mz_zip_reader_extract_file_to_heap(&reader, target.part, &size, 0);
		if (data) {
			xml.assign(static_cast<const char *>(data), size);
			mz_free(data);
		}
	}
	bool changed = false;
	for (const char *tag : target.tags)
		changed = remove_elements(xml, tag) || changed;
	if (!changed) {
		mz_zip_reader_end(&reader);
		fclose(in);
		return false;
	}

	// Write a new zip next to it: every other entry is copied unchanged.
	const std::string tmp = path + ".rw";
	FILE *out = open_utf8(tmp, "wb");
	bool ok = out != nullptr;
	mz_zip_archive writer;
	memset(&writer, 0, sizeof(writer));
	if (ok)
		ok = mz_zip_writer_init_cfile(&writer, out, 0);
	const mz_uint count = ok ? mz_zip_reader_get_num_files(&reader) : 0;
	for (mz_uint i = 0; ok && i < count; ++i) {
		char name[1024];
		mz_zip_reader_get_filename(&reader, i, name, sizeof(name));
		if (strcmp(name, target.part) == 0)
			ok = mz_zip_writer_add_mem(&writer, name, xml.data(), xml.size(), MZ_DEFAULT_LEVEL);
		else
			ok = mz_zip_writer_add_from_zip_reader(&writer, &reader, i);
	}
	if (out) {
		if (!mz_zip_writer_finalize_archive(&writer))
			ok = false;
		mz_zip_writer_end(&writer);
		fclose(out);
	}
	mz_zip_reader_end(&reader);
	fclose(in);

	std::error_code ec;
	if (!ok) {
		fs::remove(fs::u8path(tmp), ec);
		error = "could not rewrite the private copy";
		return false;
	}
	fs::rename(fs::u8path(tmp), fs::u8path(path), ec);
	if (ec) {
		fs::remove(fs::u8path(tmp), ec);
		error = "could not replace the private copy: " + ec.message();
		return false;
	}
	return true;
}

} // namespace oos
