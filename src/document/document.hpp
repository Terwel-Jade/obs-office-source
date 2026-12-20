// Document backends: one implementation per format/platform.
// A Document lives on the source's worker thread only (COM needs that on
// Windows), so implementations do not need to be thread safe.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace oos {

enum class DocKind { Presentation, WordDocument, Spreadsheet, Pdf, Unknown };

// Tightly packed BGRA (premultiplied, opaque pages have alpha 255).
struct PageImage {
	uint32_t width = 0;
	uint32_t height = 0;
	std::vector<uint8_t> bgra;
	bool empty() const { return width == 0 || height == 0 || bgra.empty(); }
};

struct OpenResult {
	bool ok = false;
	bool needs_password = false;  // file is encrypted; ask the user for their own password
	bool app_missing = false;     // required Office app is not installed
	bool not_implemented = false; // backend not built yet (scaffold phase)
	std::string error;
};

class Document {
public:
	virtual ~Document() = default;

	// password is empty unless the user typed it in the password prompt.
	// The original file is never modified by any backend.
	virtual OpenResult open(const std::string &path, const std::string &password) = 0;
	virtual void close() = 0;

	virtual int page_count() const = 0;
	// Native page size in points (1/72 inch).
	virtual bool page_size(int index, double &width_pt, double &height_pt) const = 0;
	// Render one page scaled to exactly width x height pixels.
	virtual bool render_page(int index, uint32_t width, uint32_t height, PageImage &out) = 0;
	// Render only the part (x, y, w, h) of the page as it would look scaled to
	// page_w x page_h. Used by scroll mode's tiles. The default renders the
	// whole page and crops; backends that can clip natively override it.
	virtual bool render_region(int index, uint32_t page_w, uint32_t page_h, uint32_t x, uint32_t y, uint32_t w,
				   uint32_t h, PageImage &out);

	virtual DocKind kind() const = 0;
	// Name of the Office app the backend drives ("PowerPoint", ...), or nullptr.
	virtual const char *required_app() const { return nullptr; }
	// PDF pages never get transitions (by design).
	bool supports_transitions() const { return kind() != DocKind::Pdf; }

	// Progress while open() runs, called on the worker thread: a short step
	// text and a percentage (0-100), or -1 when the step can't be measured.
	using ProgressFn = std::function<void(const std::string &step, int percent)>;
	void set_progress(ProgressFn fn) { progress_ = std::move(fn); }

protected:
	void report(const std::string &step, int percent) const
	{
		if (progress_)
			progress_(step, percent);
	}

private:
	ProgressFn progress_;
};

DocKind kind_from_path(const std::string &path);
const char *app_for_kind(DocKind kind);
// Localised text for key with %1, %2... replaced by args (for progress steps).
std::string localized(const char *key, const std::vector<std::string> &args = {});

// Picks the backend for the file type on this platform.
std::unique_ptr<Document> create_document(const std::string &path);
// Used when the real backend is missing or not implemented yet, so the
// render pipeline can still be tested end to end.
std::unique_ptr<Document> create_placeholder_document(DocKind kind, const std::string &reason);

} // namespace oos
