#include "document/office-mac/image-sequence-mac.hpp"

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <ImageIO/ImageIO.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <utility>

namespace fs = std::filesystem;

namespace oos {

    namespace {

        long trailing_number(const std::string &stem)
        {
            size_t start = stem.size();
            while (start > 0 && std::isdigit((unsigned char) stem[start - 1]))
                --start;
            return start < stem.size() ? std::strtol(stem.c_str() + start, nullptr, 10) : 0;
        }

        bool is_image(const fs::path &p)
        {
            std::string ext = p.extension().u8string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
                return (char) std::tolower(c);
            });
            return ext == ".png" || ext == ".jpg" || ext == ".jpeg";
        }

    }  // namespace

    std::vector<std::string> list_slide_images(const std::string &dir)
    {
        std::vector<std::pair<long, std::string>> found;
        std::error_code ec;
        for (auto it = fs::recursive_directory_iterator(fs::u8path(dir), ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (it->is_regular_file(ec) && is_image(it->path()))
                found.emplace_back(trailing_number(it->path().stem().u8string()), it->path().u8string());
        }
        std::sort(found.begin(), found.end());
        std::vector<std::string> out;
        out.reserve(found.size());
        for (auto &f : found)
            out.push_back(std::move(f.second));
        return out;
    }

    bool image_pixel_size(const std::string &path, int &width, int &height)
    {
        width = height = 0;
        @autoreleasepool {
            NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
            CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef) url, nullptr);
            if (!src)
                return false;
            CGImageRef img = CGImageSourceCreateImageAtIndex(src, 0, nullptr);
            if (img) {
                width = (int) CGImageGetWidth(img);
                height = (int) CGImageGetHeight(img);
                CGImageRelease(img);
            }
            CFRelease(src);
        }
        return width > 0 && height > 0;
    }

    ImageSequenceMacDocument::ImageSequenceMacDocument(DocKind kind, std::vector<std::string> files, double page_w_pt,
                                                       double page_h_pt, std::string folder_to_remove,
                                                       bool owns_folder) :
        kind_(kind),
        files_(std::move(files)),
        w_pt_(page_w_pt),
        h_pt_(page_h_pt),
        folder_(std::move(folder_to_remove)),
        owns_(owns_folder)
    {}

    ImageSequenceMacDocument::~ImageSequenceMacDocument()
    {
        close();
    }

    OpenResult ImageSequenceMacDocument::open(const std::string &, const std::string &)
    {
        OpenResult r;
        if (files_.empty()) {
            r.error = "No slide images were exported";
            return r;
        }
        r.ok = true;
        return r;
    }

    void ImageSequenceMacDocument::close()
    {
        files_.clear();
        if (owns_ && !folder_.empty()) {
            std::error_code ec;
            fs::remove_all(fs::u8path(folder_), ec);
        }
        folder_.clear();
    }

    bool ImageSequenceMacDocument::page_size(int index, double &width_pt, double &height_pt) const
    {
        if (index < 0 || index >= (int) files_.size())
            return false;
        width_pt = w_pt_;
        height_pt = h_pt_;
        return true;
    }

    bool ImageSequenceMacDocument::render_page(int index, uint32_t width, uint32_t height, PageImage &out)
    {
        if (index < 0 || index >= (int) files_.size() || width == 0 || height == 0)
            return false;
        bool ok = false;
        @autoreleasepool {
            NSURL *url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:files_[index].c_str()]];
            CGImageSourceRef src = CGImageSourceCreateWithURL((__bridge CFURLRef) url, nullptr);
            CGImageRef img = src ? CGImageSourceCreateImageAtIndex(src, 0, nullptr) : nullptr;
            if (img) {
                out.width = width;
                out.height = height;
                out.bgra.assign((size_t) width * height * 4, 0);
                CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
                // BGRA in memory, premultiplied: what the rest of the plugin expects.
                CGContextRef ctx = CGBitmapContextCreate(out.bgra.data(), width, height, 8, (size_t) width * 4, cs,
                                                         kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
                if (ctx) {
                    CGContextSetRGBFillColor(ctx, 1, 1, 1, 1);
                    CGContextFillRect(ctx, CGRectMake(0, 0, width, height));
                    CGContextSetInterpolationQuality(ctx, kCGInterpolationHigh);
                    CGContextDrawImage(ctx, CGRectMake(0, 0, width, height), img);
                    CGContextRelease(ctx);
                    ok = true;
                }
                CGColorSpaceRelease(cs);
                CGImageRelease(img);
            }
            if (src)
                CFRelease(src);
        }
        if (!ok)
            out = PageImage();
        return ok;
    }

}  // namespace oos
