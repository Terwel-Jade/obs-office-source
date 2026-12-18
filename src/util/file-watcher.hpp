#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace oos {

// Calls on_change (on the watcher thread) once the file has changed on disk
// and then stayed unchanged for debounce_ms, so a save that writes the file
// in several steps triggers one reload.
//
// Scaffold version: checks size + mtime every 250 ms. TODO(P4): switch to
// ReadDirectoryChangesW (Windows) / FSEvents (macOS) and keep this check as
// the fallback for network drives.
class FileWatcher {
public:
	using Callback = std::function<void()>;

	FileWatcher() = default;
	~FileWatcher() { stop(); }
	FileWatcher(const FileWatcher &) = delete;
	FileWatcher &operator=(const FileWatcher &) = delete;

	void start(const std::string &path, Callback on_change, int debounce_ms = 750);
	void stop();

private:
	void run(std::string path, int debounce_ms);

	Callback callback_;
	std::thread thread_;
	std::mutex mutex_;
	std::condition_variable cv_;
	bool stopping_ = false;
};

} // namespace oos
