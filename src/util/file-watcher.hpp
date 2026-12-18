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
// Windows: native change notifications (ReadDirectoryChangesW on the
// file's folder), so saves are seen at once with no polling. Elsewhere, or
// when the folder can't be watched (some network drives), it falls back to
// checking size + mtime every 250 ms. TODO(P5): FSEvents on macOS.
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
	void run_polling(const std::string &path, int debounce_ms);
#ifdef _WIN32
	bool run_native(const std::string &path, int debounce_ms); // false: use polling
	void *stop_event_ = nullptr;                                // HANDLE
#endif

	Callback callback_;
	std::thread thread_;
	std::mutex mutex_;
	std::condition_variable cv_;
	bool stopping_ = false;
};

} // namespace oos
