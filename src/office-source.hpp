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
#include "render/layout.hpp"
#include "render/transition.hpp"
#include "util/file-watcher.hpp"

#include <obs-module.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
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
	void next() { go_to(target_index_.load() + 1); }
	void prev() { go_to(target_index_.load() - 1); }
	void first() { go_to(0); }
	void last() { go_to(page_count_.load() - 1); }
	void go_to(int index);
	void reload();

	int current_index() const { return target_index_.load(); }
	int page_count() const { return page_count_.load(); }
	std::string file_path() const;

	// For the dock's previews. Returns false if the page is not rendered yet
	// (a render is queued in that case).
	bool copy_page_image(int index, PageImage &out);

	obs_source_t *source() const { return source_; }

private:
	struct Job {
		enum class Type { Open, Render, Quit } type;
		int index = 0;
	};

	void worker_loop();
	void post(Job job);
	void do_open();
	void do_render(int index);
	void queue_window(int index); // current, next and previous pages
	TransitionSpec transition_for(int index);
	void emit_slide_changed();
	void free_textures();

	obs_source_t *source_;

	// Settings
	mutable std::mutex settings_mutex_;
	std::string path_;
	RenderMode render_mode_ = RenderMode::Paged;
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

	FileWatcher watcher_;
};

// Frees the shared page-fade effect (call while graphics still exist).
void unload_effects();

} // namespace oos
