#include "document/pptx-media.hpp"

#include <miniz.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <system_error>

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

constexpr double kEmuPerPoint = 12700.0;

FILE *open_utf8(const std::string &path)
{
#ifdef _WIN32
	int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
	std::wstring w(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, w.data(), n);
	return _wfopen(w.c_str(), L"rb");
#else
	return fopen(path.c_str(), "rb");
#endif
}

class Zip {
public:
	~Zip()
	{
		if (open_)
			mz_zip_reader_end(&zip_);
		if (file_)
			fclose(file_);
	}
	bool open(const std::string &path)
	{
		file_ = open_utf8(path);
		if (!file_)
			return false;
		memset(&zip_, 0, sizeof(zip_));
		open_ = mz_zip_reader_init_cfile(&zip_, file_, 0, 0);
		return open_;
	}
	bool read(const std::string &name, std::string &out)
	{
		size_t size = 0;
		void *data = mz_zip_reader_extract_file_to_heap(&zip_, name.c_str(), &size, 0);
		if (!data)
			return false;
		out.assign(static_cast<const char *>(data), size);
		mz_free(data);
		return true;
	}
	bool extract(const std::string &name, const fs::path &dest)
	{
		int idx = mz_zip_reader_locate_file(&zip_, name.c_str(), nullptr, 0);
		if (idx < 0)
			return false;
		std::ofstream f(dest, std::ios::binary | std::ios::trunc);
		if (!f)
			return false;
		auto write = [](void *opaque, mz_uint64, const void *buf, size_t n) -> size_t {
			static_cast<std::ofstream *>(opaque)->write(static_cast<const char *>(buf), (std::streamsize)n);
			return n;
		};
		bool ok = mz_zip_reader_extract_to_callback(&zip_, (mz_uint)idx, write, &f, 0);
		f.close();
		return ok && f.good();
	}

private:
	FILE *file_ = nullptr;
	mz_zip_archive zip_;
	bool open_ = false;
};

// Value of attr="..." inside one tag's text.
std::string attr(const std::string &tag, const char *name)
{
	const std::string key = std::string(" ") + name + "=\"";
	size_t p = tag.find(key);
	if (p == std::string::npos)
		return {};
	p += key.size();
	size_t e = tag.find('"', p);
	return e == std::string::npos ? std::string() : tag.substr(p, e - p);
}

// The opening tag "<name ...>" at or after pos, or empty.
std::string find_tag(const std::string &xml, const std::string &name, size_t from = 0, size_t to = std::string::npos,
		     size_t *at = nullptr)
{
	const std::string open = "<" + name;
	size_t p = from;
	while ((p = xml.find(open, p)) != std::string::npos && p < to) {
		const char next = p + open.size() < xml.size() ? xml[p + open.size()] : '\0';
		if (next == ' ' || next == '>' || next == '/') {
			size_t e = xml.find('>', p);
			if (e == std::string::npos)
				return {};
			if (at)
				*at = p;
			return xml.substr(p, e - p + 1);
		}
		p += open.size();
	}
	return {};
}

struct Rel {
	std::string target;
	bool external = false;
};

std::map<std::string, Rel> parse_rels(const std::string &xml)
{
	std::map<std::string, Rel> rels;
	size_t p = 0, at = 0;
	for (;;) {
		std::string tag = find_tag(xml, "Relationship", p, std::string::npos, &at);
		if (tag.empty())
			break;
		rels[attr(tag, "Id")] = Rel{attr(tag, "Target"), attr(tag, "TargetMode") == "External"};
		p = at + tag.size();
	}
	return rels;
}

// "ppt/slides" + "../media/media1.mp4" -> "ppt/media/media1.mp4"
std::string resolve(const std::string &base_dir, const std::string &target)
{
	if (!target.empty() && target[0] == '/')
		return target.substr(1);
	std::vector<std::string> parts;
	auto push = [&parts](const std::string &path) {
		size_t s = 0;
		while (s <= path.size()) {
			size_t e = path.find('/', s);
			if (e == std::string::npos)
				e = path.size();
			std::string part = path.substr(s, e - s);
			if (part == "..") {
				if (!parts.empty())
					parts.pop_back();
			} else if (!part.empty() && part != ".") {
				parts.push_back(part);
			}
			s = e + 1;
		}
	};
	push(base_dir);
	push(target);
	std::string out;
	for (const auto &p : parts)
		out += (out.empty() ? "" : "/") + p;
	return out;
}

std::string file_url_to_path(std::string t)
{
	if (t.rfind("file:///", 0) == 0)
		t = t.substr(8);
	std::string out;
	for (size_t i = 0; i < t.size(); ++i) {
		if (t[i] == '%' && i + 2 < t.size()) {
			out += (char)strtol(t.substr(i + 1, 2).c_str(), nullptr, 16);
			i += 2;
		} else {
			out += t[i];
		}
	}
	return out;
}

long long to_ll(const std::string &s)
{
	return s.empty() ? 0 : strtoll(s.c_str(), nullptr, 10);
}

uint64_t fnv1a(const std::string &s, uint64_t h = 1469598103934665603ULL)
{
	for (unsigned char c : s) {
		h ^= c;
		h *= 1099511628211ULL;
	}
	return h;
}

} // namespace

std::string media_cache_dir(const std::string &pptx_path)
{
	std::error_code ec;
	const fs::path p = fs::u8path(pptx_path);
	std::string id = pptx_path + "|" + std::to_string(fs::file_size(p, ec));
	auto t = fs::last_write_time(p, ec);
	id += "|" + std::to_string((long long)t.time_since_epoch().count());
	char name[64];
	snprintf(name, sizeof(name), "media-%016llx", (unsigned long long)fnv1a(id));
	return (fs::temp_directory_path(ec) / "obs-office-source" / name).u8string();
}

bool extract_pptx_media(const std::string &pptx_path, const std::string &out_dir, int exported_pages,
			PptxMedia &out, std::string &error)
{
	out.pages.clear();
	Zip zip;
	if (!zip.open(pptx_path)) {
		error = "not a readable .pptx (zip) file";
		return false;
	}

	std::string pres, pres_rels_xml;
	if (!zip.read("ppt/presentation.xml", pres) || !zip.read("ppt/_rels/presentation.xml.rels", pres_rels_xml)) {
		error = "presentation.xml missing";
		return false;
	}
	const auto pres_rels = parse_rels(pres_rels_xml);

	const std::string sz = find_tag(pres, "p:sldSz");
	const double slide_w = (double)to_ll(attr(sz, "cx"));
	const double slide_h = (double)to_ll(attr(sz, "cy"));
	if (slide_w <= 0 || slide_h <= 0) {
		error = "slide size missing";
		return false;
	}

	// Slides in show order.
	struct SlideInfo {
		std::string part;
		bool hidden = false;
		std::vector<SlideMedia> media;
	};
	std::vector<SlideInfo> slides;
	{
		size_t p = 0, at = 0;
		for (;;) {
			std::string tag = find_tag(pres, "p:sldId", p, std::string::npos, &at);
			if (tag.empty())
				break;
			p = at + tag.size();
			auto it = pres_rels.find(attr(tag, "r:id"));
			if (it != pres_rels.end())
				slides.push_back({resolve("ppt", it->second.target)});
		}
	}

	std::error_code ec;
	const fs::path dir = fs::u8path(out_dir);
	fs::create_directories(dir, ec);
	std::map<std::string, std::string> extracted; // zip part -> file on disk

	for (SlideInfo &slide : slides) {
		std::string xml, rels_xml;
		if (!zip.read(slide.part, xml))
			continue;
		const std::string sld = find_tag(xml, "p:sld");
		slide.hidden = attr(sld, "show") == "0";

		const size_t slash = slide.part.find_last_of('/');
		const std::string base = slide.part.substr(0, slash);
		const std::string rels_part = base + "/_rels/" + slide.part.substr(slash + 1) + ".rels";
		zip.read(rels_part, rels_xml);
		const auto rels = parse_rels(rels_xml);

		size_t p = 0;
		for (;;) {
			size_t start = 0;
			if (find_tag(xml, "p:pic", p, std::string::npos, &start).empty())
				break;
			size_t end = xml.find("</p:pic>", start);
			if (end == std::string::npos)
				break;
			p = end;

			// p14:media r:embed is the embedded file; a:videoFile/audioFile r:link may
			// point at the same file or at an external (linked) one.
			std::string rid = attr(find_tag(xml, "p14:media", start, end), "r:embed");
			const std::string video_tag = find_tag(xml, "a:videoFile", start, end);
			const std::string audio_tag = find_tag(xml, "a:audioFile", start, end);
			if (video_tag.empty() && audio_tag.empty())
				continue;
			if (rid.empty())
				rid = attr(video_tag.empty() ? audio_tag : video_tag, "r:link");
			auto rel = rels.find(rid);
			if (rel == rels.end())
				continue;

			SlideMedia m;
			m.video = !video_tag.empty();
			if (rel->second.external) {
				m.file = file_url_to_path(rel->second.target);
				if (!fs::exists(fs::u8path(m.file), ec))
					continue; // linked file not on this computer
			} else {
				const std::string part = resolve(base, rel->second.target);
				auto done = extracted.find(part);
				if (done == extracted.end()) {
					const fs::path dest = dir / fs::u8path(part.substr(part.find_last_of('/') + 1));
					if (!fs::exists(dest, ec) && !zip.extract(part, dest))
						continue;
					done = extracted.emplace(part, dest.u8string()).first;
				}
				m.file = done->second;
			}

			// Geometry from the picture's own transform (EMU).
			const size_t sppr = xml.find("<p:spPr", start);
			if (sppr != std::string::npos && sppr < end) {
				const std::string off = find_tag(xml, "a:off", sppr, end);
				size_t ext_at = sppr;
				std::string ext;
				while (!(ext = find_tag(xml, "a:ext", ext_at, end, &ext_at)).empty()) {
					if (!attr(ext, "cx").empty())
						break;
					ext_at += ext.size();
				}
				m.x = to_ll(attr(off, "x")) / slide_w;
				m.y = to_ll(attr(off, "y")) / slide_h;
				m.w = to_ll(attr(ext, "cx")) / slide_w;
				m.h = to_ll(attr(ext, "cy")) / slide_h;
			}
			if (m.video && (m.w <= 0 || m.h <= 0))
				m.video = false; // no usable frame: play the sound only
			slide.media.push_back(std::move(m));
		}

		// "Loop until stopped" shows up as repeatCount="indefinite" on the media node.
		const size_t timing = xml.find("<p:timing");
		if (timing != std::string::npos && xml.find("repeatCount=\"indefinite\"", timing) != std::string::npos)
			for (auto &m : slide.media)
				m.loop = true;
	}

	// Did the export include hidden slides?
	int visible = 0;
	for (const auto &s : slides)
		visible += s.hidden ? 0 : 1;
	const bool skip_hidden = exported_pages == visible && visible != (int)slides.size();
	for (auto &s : slides) {
		if (skip_hidden && s.hidden)
			continue;
		out.pages.push_back(std::move(s.media));
	}
	(void)kEmuPerPoint;
	return true;
}

} // namespace oos
