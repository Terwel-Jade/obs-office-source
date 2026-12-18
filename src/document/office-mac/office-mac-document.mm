#include "document/office-mac/office-mac-document.hpp"

#include <plugin-support.h>
#include <obs-module.h>

#import <AppKit/AppKit.h>

namespace oos {

static NSString *bundle_id_for(DocKind kind)
{
    switch (kind) {
        case DocKind::Presentation:
            return @"com.microsoft.Powerpoint";
        case DocKind::WordDocument:
            return @"com.microsoft.Word";
        case DocKind::Spreadsheet:
            return @"com.microsoft.Excel";
        default:
            return nil;
    }
}

bool OfficeMacDocument::app_installed(DocKind kind)
{
    NSString *bundle_id = bundle_id_for(kind);
    if (!bundle_id)
        return false;
    return [[NSWorkspace sharedWorkspace] URLForApplicationWithBundleIdentifier:bundle_id] != nil;
}

OpenResult OfficeMacDocument::open(const std::string &path, const std::string &password)
{
    (void) password;
    OpenResult r;
    if (!app_installed(kind_)) {
        r.app_missing = true;
        r.error = std::string("Microsoft ") + app_for_kind(kind_) + " is not installed";
        return r;
    }

    // TODO(P5): SBApplication for the bundle id, open read-only, export
    // pages to PNG in a temp folder, decode to BGRA. Needs the
    // NSAppleEventsUsageDescription entitlement in OBS's host context.
    obs_log(LOG_INFO, "macOS backend for %s found, rendering not implemented yet: %s", app_for_kind(kind_),
            path.c_str());
    r.not_implemented = true;
    r.error = "Office macOS rendering not implemented yet (phase P5)";
    return r;
}

void OfficeMacDocument::close()
{
    page_count_ = 0;
}

bool OfficeMacDocument::page_size(int, double &, double &) const
{
    return false;
}

bool OfficeMacDocument::render_page(int, uint32_t, uint32_t, PageImage &)
{
    return false;
}

}  // namespace oos
