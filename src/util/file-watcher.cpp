#include "util/file-watcher.hpp"

#include <chrono>
#include <filesystem>
#include <system_error>

namespace fs = std::filesystem;

namespace oos {

namespace {
struct Stamp {
	bool exists = false;
	uintmax_t size = 0;
	fs::file_time_type mtime{};
	bool operator==(const Stamp &o) const { return exists == o.exists && size == o.size && mtime == o.mtime; }
	bool operator!=(const Stamp &o) const { return !(*this == o); }
};

Stamp stamp_of(const fs::path &p)
{
	Stamp s;
	std::error_code ec;
	s.size = fs::file_size(p, ec);
	if (ec)
		return s;
	s.mtime = fs::last_write_time(p, ec);
	if (ec)
		return s;
	s.exists = true;
	return s;
}
} // namespace

void FileWatcher::start(const std::string &path, Callback on_change, int debounce_ms)
{
	stop();
	if (path.empty())
		return;
	callback_ = std::move(on_change);
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stopping_ = false;
	}
	thread_ = std::thread(&FileWatcher::run, this, path, debounce_ms);
}

void FileWatcher::stop()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stopping_ = true;
	}
	cv_.notify_all();
	if (thread_.joinable())
		thread_.join();
}

void FileWatcher::run(std::string path, int debounce_ms)
{
	using clock = std::chrono::steady_clock;
	const fs::path p = fs::u8path(path);
	Stamp last = stamp_of(p);
	bool pending = false;
	clock::time_point changed_at{};

	std::unique_lock<std::mutex> lock(mutex_);
	while (!stopping_) {
		cv_.wait_for(lock, std::chrono::milliseconds(250));
		if (stopping_)
			break;

		Stamp now = stamp_of(p);
		if (now != last) {
			last = now;
			pending = true;
			changed_at = clock::now();
			continue;
		}
		if (pending && now.exists && clock::now() - changed_at >= std::chrono::milliseconds(debounce_ms)) {
			pending = false;
			lock.unlock();
			if (callback_)
				callback_();
			lock.lock();
		}
	}
}

} // namespace oos
