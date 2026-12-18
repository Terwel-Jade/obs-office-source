#include "util/file-watcher.hpp"

#include <chrono>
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
#ifdef _WIN32
	stop_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
#endif
	thread_ = std::thread(&FileWatcher::run, this, path, debounce_ms);
}

void FileWatcher::stop()
{
	{
		std::lock_guard<std::mutex> lock(mutex_);
		stopping_ = true;
	}
	cv_.notify_all();
#ifdef _WIN32
	if (stop_event_)
		SetEvent(static_cast<HANDLE>(stop_event_));
#endif
	if (thread_.joinable())
		thread_.join();
#ifdef _WIN32
	if (stop_event_) {
		CloseHandle(static_cast<HANDLE>(stop_event_));
		stop_event_ = nullptr;
	}
#endif
}

void FileWatcher::run(std::string path, int debounce_ms)
{
#ifdef _WIN32
	if (run_native(path, debounce_ms))
		return;
#endif
	run_polling(path, debounce_ms);
}

#ifdef _WIN32
bool FileWatcher::run_native(const std::string &path, int debounce_ms)
{
	using clock = std::chrono::steady_clock;
	const fs::path p = fs::u8path(path);
	const std::wstring folder = p.parent_path().wstring();
	const std::wstring name = p.filename().wstring();
	if (folder.empty() || name.empty() || !stop_event_)
		return false;

	HANDLE dir = CreateFileW(folder.c_str(), FILE_LIST_DIRECTORY,
				 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
				 FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
	if (dir == INVALID_HANDLE_VALUE)
		return false;

	OVERLAPPED ov = {};
	ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
	std::vector<DWORD> buf(16 * 1024); // DWORD-aligned, 64 KB
	const DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;

	Stamp last = stamp_of(p);
	bool pending = false;
	bool outstanding = false;
	bool ok = true;
	clock::time_point changed_at{};

	for (;;) {
		if (!outstanding) {
			ResetEvent(ov.hEvent);
			if (!ReadDirectoryChangesW(dir, buf.data(), (DWORD)(buf.size() * sizeof(DWORD)), FALSE, filter,
						   nullptr, &ov, nullptr)) {
				ok = false; // e.g. a network share: fall back to polling
				break;
			}
			outstanding = true;
		}

		DWORD timeout = 1000; // also re-check the file now and then (missed events)
		if (pending) {
			const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - changed_at);
			timeout = waited.count() >= debounce_ms ? 0 : (DWORD)(debounce_ms - waited.count());
		}
		HANDLE handles[2] = {ov.hEvent, static_cast<HANDLE>(stop_event_)};
		const DWORD w = WaitForMultipleObjects(2, handles, FALSE, timeout);
		if (w == WAIT_OBJECT_0 + 1 || w == WAIT_FAILED)
			break;

		if (w == WAIT_OBJECT_0) {
			outstanding = false;
			DWORD bytes = 0;
			if (!GetOverlappedResult(dir, &ov, &bytes, FALSE)) {
				ok = false;
				break;
			}
			bool hit = bytes == 0; // buffer overflow: assume our file changed
			for (size_t off = 0; bytes && !hit;) {
				const auto *info = reinterpret_cast<const FILE_NOTIFY_INFORMATION *>(
					reinterpret_cast<const char *>(buf.data()) + off);
				const std::wstring changed(info->FileName, info->FileNameLength / sizeof(WCHAR));
				if (_wcsicmp(changed.c_str(), name.c_str()) == 0)
					hit = true;
				if (!info->NextEntryOffset)
					break;
				off += info->NextEntryOffset;
			}
			if (hit) {
				pending = true;
				changed_at = clock::now();
			}
			continue;
		}

		// Timeout: either the debounce has passed or it's the periodic check.
		const Stamp now = stamp_of(p);
		if (!pending && now != last) {
			pending = true; // missed event (rare); debounce from here
			changed_at = clock::now();
			continue;
		}
		if (pending && clock::now() - changed_at >= std::chrono::milliseconds(debounce_ms)) {
			pending = false;
			if (now.exists && now != last) {
				last = now;
				if (callback_)
					callback_();
			}
		}
	}

	if (outstanding) {
		CancelIoEx(dir, &ov);
		DWORD bytes = 0;
		GetOverlappedResult(dir, &ov, &bytes, TRUE);
	}
	CloseHandle(ov.hEvent);
	CloseHandle(dir);
	if (ok)
		return true;
	// The folder can't be watched natively; poll unless we're stopping.
	std::lock_guard<std::mutex> lock(mutex_);
	return stopping_;
}
#endif

void FileWatcher::run_polling(const std::string &path, int debounce_ms)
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
