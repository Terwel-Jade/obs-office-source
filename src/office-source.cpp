#include "office-source.hpp"

#include "ui/office-check.hpp"
#include "ui/progress-toast.hpp"
#include "source-registry.hpp"

#include <plugin-support.h>
#include <graphics/graphics.h>
#include <graphics/vec4.h>
#include <util/bmem.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cctype>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#endif

namespace oos {

// ---------------------------------------------------------------------------
// Effects

// Created lazily on the graphics thread; destroyed when the frontend exits.
static gs_effect_t *g_fade_effect = nullptr;
static bool g_effect_tried = false;

static gs_effect_t *fade_effect()
{
	if (!g_effect_tried) {
		g_effect_tried = true;
		char *path = obs_module_file("effects/page-fade.effect");
		if (path) {
			g_fade_effect = gs_effect_create_from_file(path, nullptr);
			bfree(path);
		}
		if (!g_fade_effect)
			obs_log(LOG_WARNING, "Could not load page-fade.effect; transitions will cut");
	}
	return g_fade_effect;
}

void unload_effects()
{
	obs_enter_graphics();
	gs_effect_destroy(g_fade_effect);
	g_fade_effect = nullptr;
	g_effect_tried = true; // don't recreate during shutdown
	obs_leave_graphics();
}

// ---------------------------------------------------------------------------
// Lifecycle

OfficeSource::OfficeSource(obs_data_t *settings, obs_source_t *source) : source_(source)
{
	signal_handler_t *sh = obs_source_get_signal_handler(source_);
	signal_handler_add(sh, "void slide_changed(ptr source, int index, int count)");

	proc_handler_t *ph = obs_source_get_proc_handler(source_);
	proc_handler_add(
		ph, "void next()", [](void *d, calldata_t *) { static_cast<OfficeSource *>(d)->next(); }, this);
	proc_handler_add(
		ph, "void prev()", [](void *d, calldata_t *) { static_cast<OfficeSource *>(d)->prev(); }, this);
	proc_handler_add(
		ph, "void go_to(in int index)",
		[](void *d, calldata_t *cd) { static_cast<OfficeSource *>(d)->go_to((int)calldata_int(cd, "index")); },
		this);
	proc_handler_add(
		ph, "void get_state(out int index, out int count)",
		[](void *d, calldata_t *cd) {
			auto *self = static_cast<OfficeSource *>(d);
			calldata_set_int(cd, "index", self->current_index());
			calldata_set_int(cd, "count", self->page_count());
		},
		this);

	obs_hotkey_pair_register_source(
		source_, "OfficeSource.Next", obs_module_text("Hotkey.Next"), "OfficeSource.Prev",
		obs_module_text("Hotkey.Prev"),
		[](void *d, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->next();
			return pressed;
		},
		[](void *d, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->prev();
			return pressed;
		},
		this, this);
	obs_hotkey_register_source(
		source_, "OfficeSource.First", obs_module_text("Hotkey.First"),
		[](void *d, obs_hotkey_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->first();
		},
		this);
	obs_hotkey_register_source(
		source_, "OfficeSource.Last", obs_module_text("Hotkey.Last"),
		[](void *d, obs_hotkey_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->last();
		},
		this);
	proc_handler_add(
		ph, "void media_play_pause()",
		[](void *d, calldata_t *) { static_cast<OfficeSource *>(d)->media_toggle_pause(); }, this);
	proc_handler_add(
		ph, "void media_restart()",
		[](void *d, calldata_t *) { static_cast<OfficeSource *>(d)->media_restart_current(); }, this);
	obs_hotkey_register_source(
		source_, "OfficeSource.ToggleOverlays", obs_module_text("Hotkey.ToggleOverlays"),
		[](void *d, obs_hotkey_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->toggle_overlays();
		},
		this);
	obs_hotkey_register_source(
		source_, "OfficeSource.MediaPlayPause", obs_module_text("Hotkey.MediaPlayPause"),
		[](void *d, obs_hotkey_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->media_toggle_pause();
		},
		this);
	obs_hotkey_register_source(
		source_, "OfficeSource.MediaRestart", obs_module_text("Hotkey.MediaRestart"),
		[](void *d, obs_hotkey_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->media_restart_current();
		},
		this);
	obs_hotkey_pair_register_source(
		source_, "OfficeSource.ScrollDown", obs_module_text("Hotkey.ScrollDown"), "OfficeSource.ScrollUp",
		obs_module_text("Hotkey.ScrollUp"),
		[](void *d, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->scroll_screens(0.5);
			return pressed;
		},
		[](void *d, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->scroll_screens(-0.5);
			return pressed;
		},
		this, this);
	obs_hotkey_pair_register_source(
		source_, "OfficeSource.ZoomIn", obs_module_text("Hotkey.ZoomIn"), "OfficeSource.ZoomOut",
		obs_module_text("Hotkey.ZoomOut"),
		[](void *d, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->zoom_by(10);
			return pressed;
		},
		[](void *d, obs_hotkey_pair_id, obs_hotkey_t *, bool pressed) {
			if (pressed)
				static_cast<OfficeSource *>(d)->zoom_by(-10);
			return pressed;
		},
		this, this);

	worker_ = std::thread(&OfficeSource::worker_loop, this);
	update(settings);
}

OfficeSource::~OfficeSource()
{
	watcher_.stop();
	post({Job::Type::Quit});
	if (worker_.joinable())
		worker_.join();
	clear_media();
	free_textures();
	free_tiles();
	free_overlay_textures();
}

void OfficeSource::free_textures()
{
	obs_enter_graphics();
	gs_texture_destroy(cur_tex_);
	gs_texture_destroy(prev_tex_);
	cur_tex_ = prev_tex_ = nullptr;
	obs_leave_graphics();
}

std::string OfficeSource::file_path() const
{
	std::lock_guard<std::mutex> lock(settings_mutex_);
	return path_;
}

// ---------------------------------------------------------------------------
// Settings

void OfficeSource::update(obs_data_t *settings)
{
	const std::string path = obs_data_get_string(settings, "file");
	const uint32_t cw = (uint32_t)std::max<long long>(16, obs_data_get_int(settings, "canvas_width"));
	const uint32_t ch = (uint32_t)std::max<long long>(16, obs_data_get_int(settings, "canvas_height"));

	bool path_changed = false;
	bool layout_changed = false;
	bool overlays_changed = false;
	{
		std::lock_guard<std::mutex> lock(settings_mutex_);
		path_changed = path != path_;
		path_ = path;
		if (path_changed) {
			password_.clear();
		}

		RenderMode rm = render_mode_from_string(obs_data_get_string(settings, "render_mode"));
		SizingMode sm = sizing_mode_from_string(obs_data_get_string(settings, "sizing"));
		const int zoom = (int)std::clamp<long long>(obs_data_get_int(settings, "zoom"), 25, 400);
		layout_changed = rm != render_mode_ || sm != sizing_ || cw != canvas_w_ || ch != canvas_h_ ||
				 zoom != zoom_percent_.load();
		zoom_percent_ = zoom;
		media_autoplay_ = obs_data_get_bool(settings, "media_autoplay");
		render_mode_ = rm;
		sizing_ = sm;

		default_transition_.type = transition_from_string(obs_data_get_string(settings, "transition"));
		default_transition_.duration_ms =
			(uint32_t)std::max<long long>(0, obs_data_get_int(settings, "transition_ms"));

		overlays_ = overlays_from_settings(settings);
		{
			obs_data_array_t *oa = obs_data_get_array(settings, "overlays");
			std::string key;
			const size_t on = obs_data_array_count(oa);
			for (size_t i = 0; i < on; ++i) {
				obs_data_t *d = obs_data_array_item(oa, i);
				if (const char *j = obs_data_get_json(d))
					key += j;
				obs_data_release(d);
			}
			obs_data_array_release(oa);
			key += "|" + std::to_string(cw) + "x" + std::to_string(ch);
			if (key != overlays_key_) {
				overlays_key_ = key;
				overlays_changed = true;
			}
		}

		slide_transitions_.clear();
		obs_data_array_t *arr = obs_data_get_array(settings, "slide_transitions");
		const size_t n = obs_data_array_count(arr);
		for (size_t i = 0; i < n; ++i) {
			obs_data_t *item = obs_data_array_item(arr, i);
			TransitionSpec spec;
			spec.type = transition_from_string(obs_data_get_string(item, "type"));
			spec.duration_ms = (uint32_t)std::max<long long>(0, obs_data_get_int(item, "ms"));
			slide_transitions_[(int)obs_data_get_int(item, "slide")] = spec;
			obs_data_release(item);
		}
		obs_data_array_release(arr);
	}

	canvas_w_ = cw;
	canvas_h_ = ch;
	if (overlays_changed) {
		++overlay_gen_;
		post({Job::Type::Overlays});
	}

	if (path_changed) {
		target_index_ = 0;
		scroll_target_ = 0;
		post({Job::Type::Open});
		watcher_.start(path, [this]() {
			obs_log(LOG_INFO, "File changed on disk, reloading");
			reload();
		});
	} else if (layout_changed) {
		++layout_gen_;
		post({Job::Type::Relayout});
	}
}

TransitionSpec OfficeSource::transition_for(int index)
{
	std::lock_guard<std::mutex> lock(settings_mutex_);
	auto it = slide_transitions_.find(index);
	return it != slide_transitions_.end() ? it->second : default_transition_;
}

TransitionSpec OfficeSource::default_transition() const
{
	std::lock_guard<std::mutex> lock(settings_mutex_);
	return default_transition_;
}

bool OfficeSource::get_slide_transition(int index, TransitionSpec &out) const
{
	std::lock_guard<std::mutex> lock(settings_mutex_);
	auto it = slide_transitions_.find(index);
	if (it == slide_transitions_.end())
		return false;
	out = it->second;
	return true;
}

void OfficeSource::set_slide_transition(int index, const TransitionSpec *spec)
{
	// Rebuild the settings array (the file itself is never touched).
	std::map<int, TransitionSpec> next;
	{
		std::lock_guard<std::mutex> lock(settings_mutex_);
		next = slide_transitions_;
	}
	if (spec)
		next[index] = *spec;
	else
		next.erase(index);

	obs_data_array_t *arr = obs_data_array_create();
	for (const auto &kv : next) {
		obs_data_t *item = obs_data_create();
		obs_data_set_int(item, "slide", kv.first);
		obs_data_set_string(item, "type", transition_to_string(kv.second.type));
		obs_data_set_int(item, "ms", kv.second.duration_ms);
		obs_data_array_push_back(arr, item);
		obs_data_release(item);
	}
	obs_data_t *settings = obs_source_get_settings(source_);
	obs_data_set_array(settings, "slide_transitions", arr);
	obs_source_update(source_, settings);
	obs_data_release(settings);
	obs_data_array_release(arr);
}

// ---------------------------------------------------------------------------
// Navigation

void OfficeSource::go_to(int index)
{
	const int count = page_count_.load();
	if (count <= 0)
		return;
	index = std::clamp(index, 0, count - 1);

	if (effective_scroll_.load()) {
		std::shared_ptr<const StripLayout> strip;
		{
			std::lock_guard<std::mutex> lock(strip_mutex_);
			strip = strip_;
		}
		if (strip && index < (int)strip->tops.size()) {
			const int64_t max = strip_max_scroll(*strip, canvas_h_.load());
			scroll_target_ = std::clamp<int64_t>(strip->tops[index], 0, max);
			if (target_index_.exchange(index) != index)
				emit_slide_changed();
		}
		return;
	}

	if (target_index_.exchange(index) == index)
		return;
	queue_window(index);
	sync_media(index, true);
	emit_slide_changed();
}

void OfficeSource::next()
{
	go_to(target_index_.load() + 1);
}

void OfficeSource::prev()
{
	if (effective_scroll_.load()) {
		// Like a PDF viewer: first back to the top of the current page.
		std::shared_ptr<const StripLayout> strip;
		{
			std::lock_guard<std::mutex> lock(strip_mutex_);
			strip = strip_;
		}
		const int cur = target_index_.load();
		if (strip && cur >= 0 && cur < (int)strip->tops.size() &&
		    scroll_target_.load() > strip->tops[cur] + 2) {
			go_to(cur);
			scroll_target_ =
				std::clamp<int64_t>(strip->tops[cur], 0, strip_max_scroll(*strip, canvas_h_.load()));
			return;
		}
	}
	go_to(target_index_.load() - 1);
}

void OfficeSource::scroll_by(int64_t pixels)
{
	if (!effective_scroll_.load())
		return;
	std::shared_ptr<const StripLayout> strip;
	{
		std::lock_guard<std::mutex> lock(strip_mutex_);
		strip = strip_;
	}
	if (!strip)
		return;
	const uint32_t ch = canvas_h_.load();
	const int64_t target = std::clamp<int64_t>(scroll_target_.load() + pixels, 0, strip_max_scroll(*strip, ch));
	scroll_target_ = target;
	// "Current page" is the one under the top third of the screen.
	const int page = strip_page_at(*strip, target + ch / 3);
	if (page >= 0 && target_index_.exchange(page) != page)
		emit_slide_changed();
}

void OfficeSource::set_zoom(int percent)
{
	percent = std::clamp(percent, 25, 400);
	if (percent == zoom_percent_.load())
		return;
	obs_data_t *settings = obs_source_get_settings(source_);
	obs_data_set_int(settings, "zoom", percent);
	obs_source_update(source_, settings); // -> update() -> relayout
	obs_data_release(settings);
}

void OfficeSource::handle_nav_key(int key)
{
	const bool scroll = effective_scroll_.load();
	switch (key) {
	case NavUp:
		scroll ? scroll_steps(-1) : prev();
		break;
	case NavDown:
		scroll ? scroll_steps(1) : next();
		break;
	case NavPageUp:
		scroll ? scroll_screens(-1) : prev();
		break;
	case NavPageDown:
		scroll ? scroll_screens(1) : next();
		break;
	case NavHome:
		first();
		break;
	case NavEnd:
		if (scroll)
			scroll_by(INT64_MAX / 4);
		else
			last();
		break;
	case NavLeft:
		prev();
		break;
	case NavRight:
		next();
		break;
	default:
		break;
	}
}

void OfficeSource::reload()
{
	post({Job::Type::Open});
}

void OfficeSource::open_with_password(const std::string &password)
{
	{
		std::lock_guard<std::mutex> lock(settings_mutex_);
		password_ = password;
	}
	post({Job::Type::Open});
}

void OfficeSource::emit_slide_changed()
{
	calldata_t cd;
	calldata_init(&cd);
	calldata_set_ptr(&cd, "source", source_);
	calldata_set_int(&cd, "index", target_index_.load());
	calldata_set_int(&cd, "count", page_count_.load());
	signal_handler_signal(obs_source_get_signal_handler(source_), "slide_changed", &cd);
	calldata_free(&cd);
}

bool OfficeSource::copy_page_image(int index, PageImage &out)
{
	{
		std::lock_guard<std::mutex> lock(cache_mutex_);
		auto it = cache_.find(index);
		if (it != cache_.end() && it->second.doc_gen == doc_gen_.load() && !it->second.image.empty()) {
			out = it->second.image;
			return true;
		}
	}
	if (index >= 0 && index < page_count_.load())
		post({Job::Type::Render, index});
	return false;
}

bool OfficeSource::copy_thumbnail(int index, PageImage &out)
{
	{
		std::lock_guard<std::mutex> lock(cache_mutex_);
		auto it = thumbs_.find(index);
		if (it != thumbs_.end()) {
			out = it->second;
			return true;
		}
	}
	if (index >= 0 && index < page_count_.load())
		post({Job::Type::Thumb, index});
	return false;
}

// ---------------------------------------------------------------------------
// Worker thread

void OfficeSource::post(Job job)
{
	{
		std::lock_guard<std::mutex> lock(job_mutex_);
		for (const Job &j : jobs_) {
			if (j.type != job.type)
				continue;
			if ((job.type == Job::Type::Render || job.type == Job::Type::Thumb) && j.index == job.index)
				return;
			if (job.type == Job::Type::RenderTile && j.index == job.index && j.row == job.row &&
			    j.strip_gen == job.strip_gen)
				return;
			if (job.type == Job::Type::Relayout || job.type == Job::Type::Overlays)
				return;
		}
		if (job.type == Job::Type::Quit) {
			jobs_.push_front(job);
		} else if (job.type == Job::Type::Thumb) {
			jobs_.push_back(job);
		} else {
			// Thumbnails are background work: everything else goes ahead of them.
			auto it = std::find_if(jobs_.begin(), jobs_.end(),
					       [](const Job &j) { return j.type == Job::Type::Thumb; });
			jobs_.insert(it, job);
		}
	}
	job_cv_.notify_one();
}

void OfficeSource::queue_window(int index)
{
	// Current page first so it appears fastest, then neighbours for the
	// dock's next-slide preview and quick stepping.
	post({Job::Type::Render, index});
	if (index + 1 < page_count_.load())
		post({Job::Type::Render, index + 1});
	if (index > 0)
		post({Job::Type::Render, index - 1});
}

void OfficeSource::worker_loop()
{
#ifdef _WIN32
	// Office automation must run in a single-threaded apartment.
	const bool com_ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
#endif

	for (;;) {
		Job job;
		{
			std::unique_lock<std::mutex> lock(job_mutex_);
			job_cv_.wait(lock, [this] { return !jobs_.empty(); });
			job = jobs_.front();
			jobs_.pop_front();
		}
		if (job.type == Job::Type::Quit)
			break;
		switch (job.type) {
		case Job::Type::Open:
			do_open();
			break;
		case Job::Type::Relayout:
			rebuild_strip();
			if (!effective_scroll_.load())
				queue_window(target_index_.load());
			sync_media(target_index_.load(), false); // stops media in scroll mode
			break;
		case Job::Type::RenderTile:
			do_render_tile(job);
			break;
		case Job::Type::Overlays:
			do_render_overlays();
			break;
		case Job::Type::Thumb:
			do_render_thumb(job.index);
			break;
		default:
			do_render(job.index);
			break;
		}
	}

	doc_.reset();
#ifdef _WIN32
	if (com_ok)
		CoUninitialize();
#endif
}

void OfficeSource::do_open()
{
	const std::string path = file_path();
	opening_ = true;
	struct ClearFlag {
		std::atomic<bool> &f;
		~ClearFlag() { f = false; }
	} clear_flag{opening_};

	clear_media();
	if (doc_)
		doc_->close();
	doc_.reset();
	page_count_ = 0;
	{
		std::lock_guard<std::mutex> lock(cache_mutex_);
		cache_.clear();
		tile_cache_.clear();
		thumbs_.clear();
	}
	++doc_gen_;
	page_sizes_.clear();

	if (path.empty()) {
		rebuild_strip();
		emit_slide_changed();
		return;
	}

	const DocKind kind = kind_from_path(path);
	doc_ = create_document(path);
	if (!doc_) {
		show_open_error_popup(path, obs_module_text("Error.UnsupportedType"));
		emit_slide_changed();
		return;
	}

	std::string password;
	{
		std::lock_guard<std::mutex> lock(settings_mutex_);
		password = password_;
	}
	// Progress window while Office exports; closed when this function ends,
	// whatever the outcome (an error popup takes over on failure).
	const uintptr_t toast_key = reinterpret_cast<uintptr_t>(source_);
	struct EndToast {
		uintptr_t key;
		~EndToast() { progress_end(key); }
	} end_toast{toast_key};
	progress_begin(toast_key, path);
	doc_->set_progress([toast_key](const std::string &s, int p) { progress_update(toast_key, s, p); });

	OpenResult res = doc_->open(path, password);
	doc_->set_progress(nullptr);
	if (!res.ok) {
		if (res.app_missing) {
			show_missing_app_popup(app_for_kind(kind) ? app_for_kind(kind) : "Office", path);
		} else if (res.needs_password) {
			// Ask for the user's own password, then open() again with it.
			const bool wrong = !password.empty();
			{
				std::lock_guard<std::mutex> lock(settings_mutex_);
				password_.clear();
			}
			obs_weak_source_t *weak = obs_source_get_weak_source(source_);
			request_password(path, wrong, [weak, path](bool ok, const std::string &pw) {
				obs_source_t *src = obs_weak_source_get_source(weak);
				obs_weak_source_release(weak);
				OfficeSource *self = office_source_from(src);
				if (ok && self && self->file_path() == path)
					self->open_with_password(pw);
				obs_source_release(src);
			});
		} else if (!res.not_implemented) {
			show_open_error_popup(path, res.error);
		}

		if (res.app_missing || res.not_implemented) {
			// Keep the pipeline testable with placeholder pages.
			doc_ = create_placeholder_document(kind, res.error);
			res = doc_->open(path, std::string());
		}
		if (!res.ok) {
			doc_.reset();
			rebuild_strip();
			emit_slide_changed();
			return;
		}
	}

	doc_supports_transitions_ = doc_->supports_transitions();
	page_count_ = doc_->page_count();
	const int count = page_count_.load();
	int idx = std::clamp(target_index_.load(), 0, std::max(0, count - 1));
	target_index_ = idx;
	obs_log(LOG_INFO, "Opened '%s' (%d pages)", path.c_str(), count);

	for (int i = 0; i < count; ++i) {
		PageSizePt ps;
		if (!doc_->page_size(i, ps.width, ps.height))
			ps = PageSizePt{595.0, 842.0};
		page_sizes_.push_back(ps);
	}
	rebuild_strip();
	if (effective_scroll_.load())
		go_to(idx); // scroll to the remembered page (no-op if unchanged)
	else
		queue_window(idx);

	if (kind == DocKind::Presentation)
		load_media(path, count, doc_gen_.load());
	sync_media(idx, true);
	emit_slide_changed();
}

void OfficeSource::rebuild_strip()
{
	RenderMode mode;
	{
		std::lock_guard<std::mutex> lock(settings_mutex_);
		mode = render_mode_;
	}
	bool scroll = mode == RenderMode::Scroll;
	if (mode == RenderMode::Auto)
		scroll = doc_ && doc_->kind() != DocKind::Presentation;

	std::shared_ptr<const StripLayout> old;
	std::shared_ptr<const StripLayout> fresh;
	if (scroll && !page_sizes_.empty())
		fresh = std::make_shared<StripLayout>(
			make_strip(page_sizes_, canvas_w_.load(), zoom_percent_.load() / 100.0));
	{
		std::lock_guard<std::mutex> lock(strip_mutex_);
		old = strip_;
		strip_ = fresh;
		++strip_gen_;
	}
	{
		std::lock_guard<std::mutex> lock(cache_mutex_);
		tile_cache_.clear();
	}
	effective_scroll_ = scroll;

	if (fresh) {
		// Keep the same place in the document across zoom/size changes.
		int64_t target = scroll_target_.load();
		if (old && old->total_h > 0 && old.get() != fresh.get())
			target = (int64_t)std::llround((double)target * (double)fresh->total_h / (double)old->total_h);
		scroll_target_ = std::clamp<int64_t>(target, 0, strip_max_scroll(*fresh, canvas_h_.load()));
	}
}

void OfficeSource::do_render_tile(const Job &job)
{
	if (!doc_ || job.strip_gen != strip_gen_.load())
		return;
	std::shared_ptr<const StripLayout> strip;
	{
		std::lock_guard<std::mutex> lock(strip_mutex_);
		strip = strip_;
	}
	if (!strip || job.index < 0 || job.index >= (int)strip->heights.size())
		return;

	// Skip tiles the user has already scrolled far away from.
	const int64_t ch = canvas_h_.load();
	const int64_t tile_top = strip->tops[job.index] + (int64_t)job.row * kTileHeight;
	const int64_t target = scroll_target_.load();
	if (tile_top + kTileHeight < target - 2 * ch || tile_top > target + 3 * ch)
		return;

	const std::pair<int, int> key{job.index, job.row};
	{
		std::lock_guard<std::mutex> lock(cache_mutex_);
		auto it = tile_cache_.find(key);
		if (it != tile_cache_.end() && it->second.strip_gen == job.strip_gen)
			return;
	}

	const TileRect r = strip_tile_rect(*strip, canvas_w_.load(), job.index, job.row);
	if (r.width == 0 || r.height == 0)
		return;
	CachedTile tile;
	if (!doc_->render_region(job.index, strip->page_w, strip->heights[job.index], r.x, r.y, r.width, r.height,
				 tile.image))
		return;
	tile.strip_gen = job.strip_gen;
	std::lock_guard<std::mutex> lock(cache_mutex_);
	tile_cache_[key] = std::move(tile);
}

void OfficeSource::do_render_thumb(int index)
{
	if (!doc_ || index < 0 || index >= doc_->page_count())
		return;
	{
		std::lock_guard<std::mutex> lock(cache_mutex_);
		if (thumbs_.count(index))
			return;
	}
	double pw = 0, ph = 0;
	if (!doc_->page_size(index, pw, ph))
		return;
	const PixelSize size = scaled_page_size(pw, ph, kThumbWidth, kThumbHeight, SizingMode::Fit);
	PageImage img;
	if (!doc_->render_page(index, size.width, size.height, img))
		return;
	std::lock_guard<std::mutex> lock(cache_mutex_);
	thumbs_[index] = std::move(img);
}

void OfficeSource::do_render(int index)
{
	if (!doc_ || index < 0 || index >= doc_->page_count())
		return;

	const uint64_t dgen = doc_gen_.load();
	const uint64_t lgen = layout_gen_.load();
	{
		std::lock_guard<std::mutex> lock(cache_mutex_);
		auto it = cache_.find(index);
		if (it != cache_.end() && it->second.doc_gen == dgen && it->second.layout_gen == lgen)
			return;
	}

	double pw = 0, ph = 0;
	if (!doc_->page_size(index, pw, ph))
		return;

	SizingMode sizing;
	{
		std::lock_guard<std::mutex> lock(settings_mutex_);
		sizing = sizing_;
		// TODO(P1): Scroll mode renders a continuous strip (fit-to-width)
		// and scrolls through it; paged layout is used for now.
	}
	const PixelSize size = scaled_page_size(pw, ph, canvas_w_.load(), canvas_h_.load(), sizing);

	CachedPage page;
	if (!doc_->render_page(index, size.width, size.height, page.image))
		return;
	page.doc_gen = dgen;
	page.layout_gen = lgen;

	std::lock_guard<std::mutex> lock(cache_mutex_);
	cache_[index] = std::move(page);
	// Keep memory bounded: drop pages far from the current one.
	const int cur = target_index_.load();
	for (auto it = cache_.begin(); it != cache_.end();) {
		if (std::abs(it->first - cur) > 3)
			it = cache_.erase(it);
		else
			++it;
	}
}

// ---------------------------------------------------------------------------
// Graphics thread

void OfficeSource::tick(float seconds)
{
	tick_overlays();
	if (effective_scroll_.load() || shown_strip_) {
		if (cur_tex_ || prev_tex_) {
			free_textures();
			shown_index_ = -1;
		}
		tick_scroll(seconds);
		if (effective_scroll_.load())
			return;
	}

	transition_.tick(seconds);
	if (!transition_.active() && prev_tex_) {
		obs_enter_graphics();
		gs_texture_destroy(prev_tex_);
		prev_tex_ = nullptr;
		obs_leave_graphics();
	}

	const int target = target_index_.load();
	const uint64_t dgen = doc_gen_.load();
	const uint64_t lgen = layout_gen_.load();

	if (page_count_.load() == 0 && !opening_.load() && dgen != shown_doc_gen_) {
		// Document closed or failed: clear the output.
		free_textures();
		shown_index_ = -1;
		shown_doc_gen_ = dgen;
		return;
	}
	if (target == shown_index_ && dgen == shown_doc_gen_ && lgen == shown_layout_gen_)
		return;

	std::lock_guard<std::mutex> lock(cache_mutex_);
	auto it = cache_.find(target);
	if (it == cache_.end() || it->second.doc_gen != dgen || it->second.layout_gen != lgen ||
	    it->second.image.empty())
		return; // not rendered yet; keep showing the old page

	const PageImage &img = it->second.image;
	const uint8_t *data = img.bgra.data();

	obs_enter_graphics();
	gs_texture_t *tex = gs_texture_create(img.width, img.height, GS_BGRA, 1, &data, 0);
	const bool page_changed = target != shown_index_ && dgen == shown_doc_gen_ && cur_tex_;
	if (page_changed && doc_supports_transitions_.load()) {
		gs_texture_destroy(prev_tex_);
		prev_tex_ = cur_tex_;
		transition_.start(transition_for(target));
	} else {
		gs_texture_destroy(cur_tex_);
		gs_texture_destroy(prev_tex_);
		prev_tex_ = nullptr;
		transition_.stop();
	}
	cur_tex_ = tex;
	obs_leave_graphics();

	shown_index_ = target;
	shown_doc_gen_ = dgen;
	shown_layout_gen_ = lgen;
}

static void draw_page(gs_texture_t *tex, uint32_t cw, uint32_t ch, float opacity)
{
	if (!tex || opacity <= 0.0f)
		return;
	const Placement p = place_centered(gs_texture_get_width(tex), gs_texture_get_height(tex), cw, ch);
	if (p.width == 0 || p.height == 0)
		return;

	gs_effect_t *fade = fade_effect();
	gs_effect_t *fx = fade ? fade : obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_effect_set_texture(gs_effect_get_param_by_name(fx, "image"), tex);
	if (fade)
		gs_effect_set_float(gs_effect_get_param_by_name(fx, "opacity"), opacity);

	gs_matrix_push();
	gs_matrix_translate3f(p.dst_x, p.dst_y, 0.0f);
	while (gs_effect_loop(fx, "Draw"))
		gs_draw_sprite_subregion(tex, 0, p.src_x, p.src_y, p.width, p.height);
	gs_matrix_pop();
}

static void draw_black(uint32_t cw, uint32_t ch)
{
	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	struct vec4 black;
	vec4_set(&black, 0.0f, 0.0f, 0.0f, 1.0f);
	gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &black);
	while (gs_effect_loop(solid, "Solid"))
		gs_draw_sprite(nullptr, 0, cw, ch);
}

void OfficeSource::render()
{
	if (shown_strip_) {
		render_scroll();
		draw_overlays(target_index_.load(), canvas_w_.load(), canvas_h_.load());
		return;
	}
	if (!cur_tex_ && !prev_tex_)
		return;

	const uint32_t cw = canvas_w_.load();
	const uint32_t ch = canvas_h_.load();
	const TransitionFrame f = transition_.frame();

	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);

	if (f.active && fade_effect()) {
		if (f.black_backdrop)
			draw_black(cw, ch);
		draw_page(prev_tex_, cw, ch, f.prev_opacity);
		draw_page(cur_tex_, cw, ch, f.cur_opacity);
	} else {
		draw_page(cur_tex_, cw, ch, 1.0f);
		if (cur_tex_)
			render_media(gs_texture_get_width(cur_tex_), gs_texture_get_height(cur_tex_), cw, ch);
	}

	gs_blend_state_pop();
	draw_overlays(shown_index_, cw, ch);
}

// ---------------------------------------------------------------------------
// Text overlays

std::vector<TextOverlay> OfficeSource::overlays() const
{
	std::lock_guard<std::mutex> lock(settings_mutex_);
	return overlays_;
}

void OfficeSource::set_overlays(const std::vector<TextOverlay> &overlays)
{
	obs_data_t *settings = obs_source_get_settings(source_);
	overlays_to_settings(settings, overlays);
	obs_source_update(source_, settings); // -> update() -> Overlays job
	obs_data_release(settings);
}

void OfficeSource::do_render_overlays()
{
	const uint64_t gen = overlay_gen_.load();
	std::vector<TextOverlay> list = overlays();
	const uint32_t ch = canvas_h_.load();

	std::vector<OverlayImage> images;
	for (const TextOverlay &o : list) {
		OverlayImage oi;
		oi.overlay = o;
		if (o.visible && !o.text.empty() && !rasterize_overlay(o, ch, oi.image))
			continue;
		images.push_back(std::move(oi));
	}
	std::lock_guard<std::mutex> lock(cache_mutex_);
	overlay_images_ = std::move(images);
	overlay_images_gen_ = gen;
}

void OfficeSource::free_overlay_textures()
{
	if (overlay_tex_.empty())
		return;
	obs_enter_graphics();
	for (auto &t : overlay_tex_)
		gs_texture_destroy(t.tex);
	obs_leave_graphics();
	overlay_tex_.clear();
}

void OfficeSource::tick_overlays()
{
	std::lock_guard<std::mutex> lock(cache_mutex_);
	if (overlay_images_gen_ == shown_overlay_gen_)
		return;
	free_overlay_textures();
	obs_enter_graphics();
	for (const OverlayImage &oi : overlay_images_) {
		OverlayTexture t;
		t.overlay = oi.overlay;
		if (!oi.image.empty()) {
			const uint8_t *data = oi.image.bgra.data();
			t.tex = gs_texture_create(oi.image.width, oi.image.height, GS_BGRA, 1, &data, 0);
		}
		overlay_tex_.push_back(t);
	}
	obs_leave_graphics();
	shown_overlay_gen_ = overlay_images_gen_;
}

void OfficeSource::draw_overlays(int index, uint32_t cw, uint32_t ch)
{
	if (overlay_tex_.empty() || overlays_hidden_.load())
		return;
	gs_effect_t *fx = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_eparam_t *image = gs_effect_get_param_by_name(fx, "image");
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA); // premultiplied
	for (const OverlayTexture &t : overlay_tex_) {
		if (!t.tex || !t.overlay.shows_on(index))
			continue;
		gs_effect_set_texture(image, t.tex);
		gs_matrix_push();
		gs_matrix_translate3f((float)std::round(t.overlay.x * cw), (float)std::round(t.overlay.y * ch), 0.0f);
		while (gs_effect_loop(fx, "Draw"))
			gs_draw_sprite(t.tex, 0, 0, 0);
		gs_matrix_pop();
	}
	gs_blend_state_pop();
}

// ---------------------------------------------------------------------------
// Embedded media

static bool is_pptx_package(const std::string &path)
{
	const size_t dot = path.find_last_of('.');
	if (dot == std::string::npos)
		return false;
	std::string ext = path.substr(dot + 1);
	for (char &c : ext)
		c = (char)std::tolower((unsigned char)c);
	return ext == "pptx" || ext == "ppsx" || ext == "pptm" || ext == "potx";
}

std::shared_ptr<OfficeSource::MediaSet> OfficeSource::media_snapshot() const
{
	std::lock_guard<std::mutex> lock(media_mutex_);
	return media_;
}

void OfficeSource::load_media(const std::string &path, int page_count, uint64_t doc_gen)
{
	if (!is_pptx_package(path))
		return; // legacy .ppt: no media support (TODO)

	PptxMedia found;
	std::string error;
	if (!extract_pptx_media(path, media_cache_dir(path), page_count, found, error)) {
		if (!error.empty())
			obs_log(LOG_WARNING, "Embedded media not loaded: %s", error.c_str());
		return;
	}
	if (found.empty())
		return;

	auto set = std::make_shared<MediaSet>();
	set->doc_gen = doc_gen;
	int n = 0;
	for (size_t page = 0; page < found.pages.size(); ++page) {
		for (const SlideMedia &m : found.pages[page]) {
			obs_data_t *s = obs_data_create();
			obs_data_set_bool(s, "is_local_file", true);
			obs_data_set_string(s, "local_file", m.file.c_str());
			obs_data_set_bool(s, "looping", m.loop);
			obs_data_set_bool(s, "restart_on_activate", false);
			obs_data_set_bool(s, "close_when_inactive", false);
			obs_data_set_bool(s, "clear_on_media_end", false);
			obs_data_set_bool(s, "hw_decode", true);
			const std::string name = "office-media-" + std::to_string(page + 1) + "-" + std::to_string(++n);
			obs_source_t *child = obs_source_create_private("ffmpeg_source", name.c_str(), s);
			obs_data_release(s);
			if (!child) {
				obs_log(LOG_WARNING, "Could not create a media source for %s", m.file.c_str());
				continue;
			}
			obs_source_media_stop(child); // only plays while its slide is shown
			obs_source_add_active_child(source_, child);
			obs_source_add_audio_capture_callback(child, &OfficeSource::on_child_audio, this);
			MediaItem item;
			item.source = child;
			item.page = (int)page;
			item.info = m;
			set->items.push_back(std::move(item));
		}
	}
	obs_log(LOG_INFO, "Embedded media: %d item(s)", (int)set->items.size());
	std::lock_guard<std::mutex> lock(media_mutex_);
	media_ = std::move(set);
}

void OfficeSource::clear_media()
{
	std::shared_ptr<MediaSet> old;
	{
		std::lock_guard<std::mutex> lock(media_mutex_);
		old.swap(media_);
	}
	if (!old)
		return;
	// Other threads only hold a snapshot for the length of one call; wait for
	// them so no child is released while it is being drawn or mixed.
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
	while (old.use_count() > 1 && std::chrono::steady_clock::now() < deadline)
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	audio_owner_ = nullptr;
	for (MediaItem &item : old->items) {
		// After this returns the callback can't run again (same mutex).
		obs_source_remove_audio_capture_callback(item.source, &OfficeSource::on_child_audio, this);
		obs_source_media_stop(item.source);
		obs_source_remove_active_child(source_, item.source);
		obs_source_release(item.source);
	}
}

int OfficeSource::media_count(int page) const
{
	auto set = media_snapshot();
	if (!set)
		return 0;
	int n = 0;
	for (const MediaItem &item : set->items)
		n += item.page == page;
	return n;
}

void OfficeSource::sync_media(int page, bool restart)
{
	auto set = media_snapshot();
	if (!set)
		return;
	// Media plays only in paged mode, while the source is on Program/Preview.
	const bool can_play = !effective_scroll_.load() && obs_source_showing(source_);
	obs_source_t *owner = nullptr;
	for (const MediaItem &item : set->items) {
		if (can_play && item.page == page && !owner)
			owner = item.source;
	}
	audio_owner_ = owner;
	for (const MediaItem &item : set->items) {
		const obs_media_state st = obs_source_media_get_state(item.source);
		const bool busy = st == OBS_MEDIA_STATE_PLAYING || st == OBS_MEDIA_STATE_PAUSED ||
				  st == OBS_MEDIA_STATE_OPENING || st == OBS_MEDIA_STATE_BUFFERING;
		if (can_play && item.page == page) {
			if (restart && media_autoplay_.load())
				obs_source_media_restart(item.source);
		} else if (busy) {
			obs_source_media_stop(item.source);
		}
	}
}

void OfficeSource::media_toggle_pause()
{
	auto set = media_snapshot();
	if (!set || effective_scroll_.load())
		return;
	const int page = target_index_.load();
	for (const MediaItem &item : set->items) {
		if (item.page != page)
			continue;
		switch (obs_source_media_get_state(item.source)) {
		case OBS_MEDIA_STATE_PLAYING:
			obs_source_media_play_pause(item.source, true);
			break;
		case OBS_MEDIA_STATE_PAUSED:
			obs_source_media_play_pause(item.source, false);
			break;
		default:
			obs_source_media_restart(item.source);
			break;
		}
	}
}

void OfficeSource::media_restart_current()
{
	auto set = media_snapshot();
	if (!set || effective_scroll_.load())
		return;
	const int page = target_index_.load();
	for (const MediaItem &item : set->items)
		if (item.page == page)
			obs_source_media_restart(item.source);
}

void OfficeSource::show()
{
	// Like PowerPoint starting the slide show: the current slide's media
	// starts when the source appears.
	sync_media(target_index_.load(), true);
}

void OfficeSource::hide()
{
	sync_media(-1, false);
}

void OfficeSource::render_media(uint32_t tex_w, uint32_t tex_h, uint32_t cw, uint32_t ch)
{
	auto set = media_snapshot();
	if (!set || set->doc_gen != shown_doc_gen_)
		return;
	const Placement p = place_centered(tex_w, tex_h, cw, ch);
	// Where the whole page lies on the canvas (it may be cropped by Fill/Full).
	const float ox = p.dst_x - (float)p.src_x;
	const float oy = p.dst_y - (float)p.src_y;

	for (const MediaItem &item : set->items) {
		if (item.page != shown_index_ || !item.info.video)
			continue;
		const obs_media_state st = obs_source_media_get_state(item.source);
		if (st != OBS_MEDIA_STATE_PLAYING && st != OBS_MEDIA_STATE_PAUSED && st != OBS_MEDIA_STATE_ENDED)
			continue; // the poster frame is already in the slide picture
		const uint32_t vw = obs_source_get_width(item.source);
		const uint32_t vh = obs_source_get_height(item.source);
		if (!vw || !vh)
			continue;
		const float rx = ox + (float)(item.info.x * tex_w);
		const float ry = oy + (float)(item.info.y * tex_h);
		const float rw = (float)(item.info.w * tex_w);
		const float rh = (float)(item.info.h * tex_h);
		if (rw < 1.0f || rh < 1.0f)
			continue;
		gs_matrix_push();
		gs_matrix_translate3f(rx, ry, 0.0f);
		gs_matrix_scale3f(rw / (float)vw, rh / (float)vh, 1.0f);
		obs_source_video_render(item.source);
		gs_matrix_pop();
	}
}

void OfficeSource::on_child_audio(void *param, obs_source_t *child, const struct audio_data *data, bool muted)
{
	// Runs on the child's decode thread. Re-emit the child's audio as this
	// source's own audio, so the source gets a normal Audio Mixer channel
	// (meter, volume, mute, monitoring). One child at a time owns the audio.
	auto *self = static_cast<OfficeSource *>(param);
	if (muted || !data || child != self->audio_owner_.load())
		return;
	const struct audio_output_info *aoi = audio_output_get_info(obs_get_audio());
	if (!aoi)
		return;
	struct obs_source_audio out = {};
	for (size_t i = 0; i < MAX_AV_PLANES; ++i)
		out.data[i] = data->data[i];
	out.frames = data->frames;
	out.speakers = aoi->speakers;
	out.format = aoi->format; // capture callbacks get libobs's output format
	out.samples_per_sec = aoi->samples_per_sec;
	out.timestamp = data->timestamp;
	obs_source_output_audio(self->source_, &out);
}

void OfficeSource::enum_active(obs_source_enum_proc_t cb, void *param)
{
	auto set = media_snapshot();
	if (!set)
		return;
	for (const MediaItem &item : set->items)
		cb(source_, item.source, param);
}

// ---------------------------------------------------------------------------
// Scroll mode (graphics thread)

void OfficeSource::free_tiles()
{
	if (tile_tex_.empty())
		return;
	obs_enter_graphics();
	for (auto &kv : tile_tex_)
		gs_texture_destroy(kv.second);
	obs_leave_graphics();
	tile_tex_.clear();
}

void OfficeSource::tick_scroll(float seconds)
{
	std::shared_ptr<const StripLayout> strip;
	uint64_t gen;
	{
		std::lock_guard<std::mutex> lock(strip_mutex_);
		strip = strip_;
		gen = strip_gen_.load();
	}
	if (strip != shown_strip_) {
		free_tiles();
		const bool first = !shown_strip_;
		shown_strip_ = strip;
		if (first)
			scroll_pos_ = (double)scroll_target_.load(); // no animated jump when the mode starts
	}
	if (!strip)
		return;

	// Smooth scrolling: ease towards the target (about 150 ms to settle).
	const double target = (double)scroll_target_.load();
	const double k = 1.0 - std::exp(-(double)seconds * 18.0);
	scroll_pos_ += (target - scroll_pos_) * k;
	if (std::fabs(target - scroll_pos_) < 0.5)
		scroll_pos_ = target;

	const uint32_t cw = canvas_w_.load();
	const uint32_t ch = canvas_h_.load();
	const int64_t pos = (int64_t)std::floor(scroll_pos_);

	// Visible tiles first, then one screen above and below for smooth scrolling.
	std::vector<TileDraw> wanted = strip_visible_tiles(*strip, cw, ch, pos);
	for (const TileDraw &t : strip_visible_tiles(*strip, cw, ch * 3, pos - (int64_t)ch))
		wanted.push_back(t);

	std::set<std::pair<int, int>> keep;
	std::vector<std::pair<int, int>> missing;
	{
		std::lock_guard<std::mutex> lock(cache_mutex_);
		for (const TileDraw &t : wanted) {
			const std::pair<int, int> key{t.page, t.row};
			if (!keep.insert(key).second || tile_tex_.count(key))
				continue;
			auto it = tile_cache_.find(key);
			if (it != tile_cache_.end() && it->second.strip_gen == gen && !it->second.image.empty()) {
				const PageImage &img = it->second.image;
				const uint8_t *data = img.bgra.data();
				obs_enter_graphics();
				tile_tex_[key] = gs_texture_create(img.width, img.height, GS_BGRA, 1, &data, 0);
				obs_leave_graphics();
				tile_cache_.erase(it); // the GPU copy is enough
			} else {
				missing.push_back(key);
			}
		}
	}
	for (const auto &key : missing)
		post({Job::Type::RenderTile, key.first, key.second, gen});

	// Drop textures that scrolled well out of range.
	for (auto it = tile_tex_.begin(); it != tile_tex_.end();) {
		if (!keep.count(it->first)) {
			obs_enter_graphics();
			gs_texture_destroy(it->second);
			obs_leave_graphics();
			it = tile_tex_.erase(it);
		} else {
			++it;
		}
	}
}

void OfficeSource::render_scroll()
{
	const StripLayout &strip = *shown_strip_;
	const uint32_t cw = canvas_w_.load();
	const uint32_t ch = canvas_h_.load();
	const double base = std::floor(scroll_pos_);
	const float frac = (float)(scroll_pos_ - base);

	gs_effect_t *fx = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_eparam_t *image = gs_effect_get_param_by_name(fx, "image");

	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	for (const TileDraw &t : strip_visible_tiles(strip, cw, ch, (int64_t)base)) {
		auto it = tile_tex_.find({t.page, t.row});
		if (it == tile_tex_.end() || !it->second)
			continue; // still rendering
		gs_effect_set_texture(image, it->second);
		gs_matrix_push();
		gs_matrix_translate3f(t.dst_x, t.dst_y - frac, 0.0f);
		while (gs_effect_loop(fx, "Draw"))
			gs_draw_sprite_subregion(it->second, 0, 0, t.src_y, t.width, t.height);
		gs_matrix_pop();
	}
	gs_blend_state_pop();
}

// ---------------------------------------------------------------------------
// obs_source_info

static const char *kFileFilter =
	"Documents (*.pptx *.ppsx *.ppt *.docx *.doc *.xlsx *.xlsm *.xls *.pdf);;"
	"PowerPoint (*.pptx *.ppsx *.ppt);;Word (*.docx *.doc);;Excel (*.xlsx *.xlsm *.xls);;PDF (*.pdf);;"
	"All files (*.*)";

static obs_properties_t *get_properties(void *data)
{
	auto *self = static_cast<OfficeSource *>(data);
	obs_properties_t *props = obs_properties_create();

	std::string dir;
	if (self) {
		std::string path = self->file_path();
		size_t slash = path.find_last_of("/\\");
		if (slash != std::string::npos)
			dir = path.substr(0, slash);
	}
	obs_properties_add_path(props, "file", obs_module_text("Prop.File"), OBS_PATH_FILE, kFileFilter,
				dir.empty() ? nullptr : dir.c_str());

	obs_properties_add_int(props, "canvas_width", obs_module_text("Prop.Width"), 16, 8192, 1);
	obs_properties_add_int(props, "canvas_height", obs_module_text("Prop.Height"), 16, 8192, 1);

	obs_property_t *p = obs_properties_add_list(props, "render_mode", obs_module_text("Prop.RenderMode"),
						    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, obs_module_text("RenderMode.Auto"), "auto");
	obs_property_list_add_string(p, obs_module_text("RenderMode.Paged"), "paged");
	obs_property_list_add_string(p, obs_module_text("RenderMode.Scroll"), "scroll");

	p = obs_properties_add_list(props, "sizing", obs_module_text("Prop.Sizing"), OBS_COMBO_TYPE_LIST,
				    OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, obs_module_text("Sizing.Fit"), "fit");
	obs_property_list_add_string(p, obs_module_text("Sizing.Stretch"), "stretch");
	obs_property_list_add_string(p, obs_module_text("Sizing.Full"), "full");
	obs_property_list_add_string(p, obs_module_text("Sizing.Fill"), "fill");

	p = obs_properties_add_int_slider(props, "zoom", obs_module_text("Prop.Zoom"), 25, 400, 5);
	obs_property_int_set_suffix(p, "%");
	obs_property_set_long_description(p, obs_module_text("Prop.Zoom.Help"));

	p = obs_properties_add_list(props, "transition", obs_module_text("Prop.Transition"), OBS_COMBO_TYPE_LIST,
				    OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(p, obs_module_text("Transition.Cut"), "cut");
	obs_property_list_add_string(p, obs_module_text("Transition.Fade"), "fade");
	obs_property_list_add_string(p, obs_module_text("Transition.FadeToBlack"), "fade_to_black");

	p = obs_properties_add_int(props, "transition_ms", obs_module_text("Prop.TransitionMs"), 0, 10000, 50);
	obs_property_int_set_suffix(p, " ms");

	p = obs_properties_add_bool(props, "media_autoplay", obs_module_text("Prop.MediaAutoplay"));
	obs_property_set_long_description(p, obs_module_text("Prop.MediaAutoplay.Help"));

	obs_properties_add_button(props, "apply_all", obs_module_text("Prop.ApplyAll"),
				  [](obs_properties_t *, obs_property_t *, void *d) {
					  // Drop per-slide overrides so every slide uses the default.
					  auto *s = static_cast<OfficeSource *>(d);
					  obs_data_t *settings = obs_source_get_settings(s->source());
					  obs_data_array_t *empty = obs_data_array_create();
					  obs_data_set_array(settings, "slide_transitions", empty);
					  obs_data_array_release(empty);
					  obs_source_update(s->source(), settings);
					  obs_data_release(settings);
					  return true;
				  });

	obs_properties_add_button(props, "prev", obs_module_text("Prop.Prev"),
				  [](obs_properties_t *, obs_property_t *, void *d) {
					  static_cast<OfficeSource *>(d)->prev();
					  return false;
				  });
	obs_properties_add_button(props, "next", obs_module_text("Prop.Next"),
				  [](obs_properties_t *, obs_property_t *, void *d) {
					  static_cast<OfficeSource *>(d)->next();
					  return false;
				  });
	obs_properties_add_button(props, "reload", obs_module_text("Prop.Reload"),
				  [](obs_properties_t *, obs_property_t *, void *d) {
					  static_cast<OfficeSource *>(d)->reload();
					  return false;
				  });
	return props;
}

static void get_defaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "canvas_width", 1920);
	obs_data_set_default_int(settings, "canvas_height", 1080);
	obs_data_set_default_string(settings, "render_mode", "auto");
	obs_data_set_default_int(settings, "zoom", 100);
	obs_data_set_default_string(settings, "sizing", "fit");
	obs_data_set_default_string(settings, "transition", "fade");
	obs_data_set_default_int(settings, "transition_ms", 500);
	obs_data_set_default_bool(settings, "media_autoplay", true);
}

void OfficeSource::register_source()
{
	obs_source_info info = {};
	info.id = kSourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	// AUDIO: embedded slide media plays through private child media sources;
	// their sound is re-emitted as this source's audio (see on_child_audio),
	// so it has its own Audio Mixer channel. (OBS forbids AUDIO together
	// with COMPOSITE, so this is not a composite source.)
	// INTERACTION: right-click > Interact gives mouse wheel and arrow keys.
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_INTERACTION;
	info.enum_active_sources = [](void *data, obs_source_enum_proc_t cb, void *param) {
		static_cast<OfficeSource *>(data)->enum_active(cb, param);
	};
	info.show = [](void *data) {
		static_cast<OfficeSource *>(data)->show();
	};
	info.hide = [](void *data) {
		static_cast<OfficeSource *>(data)->hide();
	};
	info.mouse_wheel = [](void *data, const struct obs_mouse_event *, int x_delta, int y_delta) {
		(void)x_delta;
		auto *self = static_cast<OfficeSource *>(data);
		if (self->scroll_mode())
			self->scroll_steps(-(double)y_delta / 120.0);
		else if (y_delta < 0)
			self->next();
		else if (y_delta > 0)
			self->prev();
	};
	info.key_click = [](void *data, const struct obs_key_event *event, bool key_up) {
		if (key_up || !event)
			return;
		int key = -1;
#if defined(_WIN32)
		switch (event->native_vkey) {
		case 0x26:
			key = NavUp;
			break; // VK_UP
		case 0x28:
			key = NavDown;
			break; // VK_DOWN
		case 0x21:
			key = NavPageUp;
			break; // VK_PRIOR
		case 0x22:
			key = NavPageDown;
			break; // VK_NEXT
		case 0x24:
			key = NavHome;
			break; // VK_HOME
		case 0x23:
			key = NavEnd;
			break; // VK_END
		case 0x25:
			key = NavLeft;
			break; // VK_LEFT
		case 0x27:
			key = NavRight;
			break; // VK_RIGHT
		case 0x20:
			key = NavPageDown;
			break; // VK_SPACE
		}
#elif defined(__APPLE__)
		switch (event->native_vkey) {
		case 126:
			key = NavUp;
			break;
		case 125:
			key = NavDown;
			break;
		case 116:
			key = NavPageUp;
			break;
		case 121:
			key = NavPageDown;
			break;
		case 115:
			key = NavHome;
			break;
		case 119:
			key = NavEnd;
			break;
		case 123:
			key = NavLeft;
			break;
		case 124:
			key = NavRight;
			break;
		case 49:
			key = NavPageDown;
			break; // space
		}
#endif
		if (key >= 0)
			static_cast<OfficeSource *>(data)->handle_nav_key(key);
	};
	info.icon_type = OBS_ICON_TYPE_SLIDESHOW;
	info.get_name = [](void *) {
		return obs_module_text("SourceName");
	};
	info.create = [](obs_data_t *settings, obs_source_t *source) -> void * {
		return new OfficeSource(settings, source);
	};
	info.destroy = [](void *data) {
		delete static_cast<OfficeSource *>(data);
	};
	info.update = [](void *data, obs_data_t *settings) {
		static_cast<OfficeSource *>(data)->update(settings);
	};
	info.get_defaults = get_defaults;
	info.get_properties = get_properties;
	info.get_width = [](void *data) {
		return static_cast<OfficeSource *>(data)->width();
	};
	info.get_height = [](void *data) {
		return static_cast<OfficeSource *>(data)->height();
	};
	info.video_tick = [](void *data, float seconds) {
		static_cast<OfficeSource *>(data)->tick(seconds);
	};
	info.video_render = [](void *data, gs_effect_t *) {
		static_cast<OfficeSource *>(data)->render();
	};
	obs_register_source(&info);
}

} // namespace oos
