// The "Office / PDF Document" OBS source.
//
// Threads:
//  - UI / hotkey threads call next()/prev()/go_to() and update().
//  - A worker thread owns the Document (COM STA on Windows), opens files and
//    renders pages into a small cache.
//  - The OBS graphics thread uploads cached pages to textures in tick() and
//    composites them (with transitions) in render().
#pragma once

#include "document/document.hpp"
#include "document/pptx-media.hpp"
#include "render/layout.hpp"
#include "render/transition.hpp"
#include "util/file-watcher.hpp"

#include <obs-module.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>

namespace oos {

constexpr const char *kSourceId = "office_document_source";

class OfficeSource {
public:
	OfficeSource(obs_data_t *settings, obs_source_t *source);
	~OfficeSource();

	static void register_source();

	void update(obs_data_t *settings);
	void tick(float seconds);
	void render();
	uint32_t width() const { return canvas_w_.load(); }
	uint32_t height() const { return canvas_h_.load(); }

	// Navigation (any thread).
	void next();
	void prev();
	void first() { go_to(0); }
	void last() { go_to(page_count_.load() - 1); }
	void go_to(int index);
	void reload();

	// Scroll mode (any thread). Ignored in paged mode.
	void scroll_by(int64_t pixels);
	void scroll_screens(double screens) { scroll_by((int64_t)(screens * canvas_h_.load() * 0.9)); }
	void scroll_steps(double steps) { scroll_by((int64_t)(steps * canvas_h_.load() / 8.0)); }
	// Zoom in percent (25-400). Saved into the source settings.
	void set_zoom(int percent);
	void zoom_by(int delta_percent) { set_zoom(zoom_percent_.load() + delta_percent); }
	int zoom_percent() const { return zoom_percent_.load(); }
	bool scroll_mode() const { return effective_scroll_.load(); }
	// Arrow/Page keys from the Interact window and the dock.
	void handle_nav_key(int key); // NavKey values

	int current_index() const { return target_index_.load(); }
	int page_count() const { return page_count_.load(); }
	std::string file_path() const;

	// For the dock's previews. Returns false if the page is not rendered yet
	// (a render is queued in that case).
	bool copy_page_image(int index, PageImage &out);

	obs_source_t *source() const { return source_; }

	// Per-slide transitions ("transition into slide N"). get returns false
	// when the slide uses the source's default. set(nullptr) clears it.
	bool get_slide_transition(int index, TransitionSpec &out) const;
	void set_slide_transition(int index, const TransitionSpec *spec);
	TransitionSpec default_transition() const;
	bool supports_transitions() const { return doc_supports_transitions_.load(); }

	// Embedded media (paged .pptx). Video is drawn over the slide picture
	// at the shape's position; audio is mixed into this source's audio.
	int media_count(int page) const;
	void media_toggle_pause(); // pause/resume the current slide's media
	void media_restart_current();
	void show();
	void hide();
	void enum_active(obs_source_enum_proc_t cb, void *param);

private:
	struct Job {
		enum class Type { Open, Relayout, Render, RenderTile, Quit } type;
		int index = 0; // page
		int row = 0;   // tile row (RenderTile)
		uint64_t strip_gen = 0;
	};

	void worker_loop();
	void post(Job job);
	void do_open();
	void do_render(int index);
	void do_render_tile(const Job &job);
	void rebuild_strip(); // worker: page sizes + canvas/zoom -> strip_
	void tick_scroll(float seconds);
	void render_scroll();
	void free_tiles();
	void queue_window(int index); // current, next and previous pages
	TransitionSpec transition_for(int index);
	void emit_slide_changed();
	void free_textures();

	// Media (worker creates/destroys children; others take snapshots).
	struct MediaItem {
		obs_source_t *source = nullptr; // private ffmpeg_source
		int page = 0;
		SlideMedia info;
	};
	struct MediaSet {
		uint64_t doc_gen = 0;
		std::vector<MediaItem> items;
	};
	std::shared_ptr<MediaSet> media_snapshot() const;
	void load_media(const std::string &path, int page_count, uint64_t doc_gen); // worker
	void clear_media(); // worker / destructor
	void sync_media(int page, bool restart); // any thread
	void render_media(uint32_t tex_w, uint32_t tex_h, uint32_t cw, uint32_t ch); // graphics

	mutable std::mutex media_mutex_;
	std::shared_ptr<MediaSet> media_;
	std::atomic<bool> media_autoplay_{true};
	std::atomic<obs_source_t *> audio_owner_{nullptr}; // child whose sound is forwarded
	static void on_child_audio(void *param, obs_source_t *child, const struct audio_data *data, bool muted);

	obs_source_t *source_;

	// Settings
	mutable std::mutex settings_mutex_;
	std::string path_;
	RenderMode render_mode_ = RenderMode::Auto;
	SizingMode sizing_ = SizingMode::Fit;
	TransitionSpec default_transition_;
	std::map<int, TransitionSpec> slide_transitions_; // per-slide overrides
	std::atomic<uint32_t> canvas_w_{1920};
	std::atomic<uint32_t> canvas_h_{1080};
	std::atomic<uint64_t> layout_gen_{0}; // bumps when size/mode change

	// Navigation
	std::atomic<int> target_index_{0};
	std::atomic<int> page_count_{0};
	std::atomic<bool> doc_supports_transitions_{true};

	// Scroll mode
	std::atomic<bool> effective_scroll_{false}; // render mode resolved for this document
	std::atomic<int> zoom_percent_{100};
	std::atomic<int64_t> scroll_target_{0};      // where scrolling is heading, strip pixels
	std::mutex strip_mutex_;
	std::shared_ptr<const StripLayout> strip_; // current layout (null in paged mode)
	std::atomic<uint64_t> strip_gen_{0};
	std::vector<PageSizePt> page_sizes_; // worker thread only
	struct CachedTile {
		PageImage image;
		uint64_t strip_gen = 0;
	};
	std::map<std::pair<int, int>, CachedTile> tile_cache_; // under cache_mutex_

	// Worker
	std::thread worker_;
	std::mutex job_mutex_;
	std::condition_variable job_cv_;
	std::deque<Job> jobs_;
	std::unique_ptr<Document> doc_; // worker thread only

	// Rendered page cache (worker writes, graphics/UI read)
	struct CachedPage {
		PageImage image;
		uint64_t layout_gen = 0;
		uint64_t doc_gen = 0;
	};
	std::mutex cache_mutex_;
	std::map<int, CachedPage> cache_;
	std::atomic<uint64_t> doc_gen_{0}; // bumps on every (re)open
	std::atomic<bool> opening_{false}; // keep the old page on screen while reloading

	// Graphics thread state
	gs_texture_t *cur_tex_ = nullptr;
	gs_texture_t *prev_tex_ = nullptr;
	int shown_index_ = -1;
	uint64_t shown_doc_gen_ = 0;
	uint64_t shown_layout_gen_ = 0;
	TransitionState transition_;
	double scroll_pos_ = 0.0; // eased towards scroll_target_
	std::shared_ptr<const StripLayout> shown_strip_;
	std::map<std::pair<int, int>, gs_texture_t *> tile_tex_;
	int last_signalled_page_ = -1;

	FileWatcher watcher_;
};

enum NavKey { NavUp, NavDown, NavPageUp, NavPageDown, NavHome, NavEnd, NavLeft, NavRight };

// Frees the shared page-fade effect (call while graphics still exist).
void unload_effects();

} // namespace oos
