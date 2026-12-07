#include "Cups.hpp"
#include "Log.hpp"

#include <cups/cups.h>

#include <algorithm>
#include <cstdio>

// Cups.cpp -- IPP Get-Printer-Attributes against the local CUPS, flattened.

namespace pmgr::cups {

namespace {

// One value of an attribute as text: enums by their keyword ("idle"),
// resolutions as CUPS prints them ("1200x600dpi"), booleans as true/false.
std::string value_text(ipp_attribute_t* attr, int i) {
    const char* name = ippGetName(attr);
    switch (ippGetValueTag(attr)) {
    case IPP_TAG_INTEGER: return std::to_string(ippGetInteger(attr, i));
    case IPP_TAG_ENUM:    return ippEnumString(name ? name : "", ippGetInteger(attr, i));
    case IPP_TAG_BOOLEAN: return ippGetBoolean(attr, i) ? "true" : "false";
    case IPP_TAG_RESOLUTION: {
        ipp_res_t units;
        int y = 0;
        int x = ippGetResolution(attr, i, &y, &units);
        char buf[48];
        std::snprintf(buf, sizeof buf, "%dx%d%s", x, y, units == IPP_RES_PER_INCH ? "dpi" : "dpcm");
        return buf;
    }
    case IPP_TAG_TEXT: case IPP_TAG_NAME: case IPP_TAG_KEYWORD: case IPP_TAG_URI:
    case IPP_TAG_MIMETYPE: case IPP_TAG_CHARSET: case IPP_TAG_LANGUAGE:
    case IPP_TAG_TEXTLANG: case IPP_TAG_NAMELANG: case IPP_TAG_URISCHEME: {
        const char* s = ippGetString(attr, i, nullptr);
        return s ? s : "";
    }
    default: return {};
    }
}

// A media-col collection's members, flattened with dotted names for the one
// level of nesting it has: "media-size.x-dimension", "media-top-margin".
void flatten(ipp_t* col, const std::string& prefix, std::map<std::string, std::string>& out) {
    for (ipp_attribute_t* m = ippFirstAttribute(col); m; m = ippNextAttribute(col)) {
        const char* n = ippGetName(m);
        if (!n) continue;
        const std::string key = prefix + n;
        if (ippGetValueTag(m) == IPP_TAG_BEGIN_COLLECTION) {
            // Range-of-integer dimensions (custom sizes) come back empty below,
            // which core reads as "a range, not a size".
            if (ipp_t* sub = ippGetCollection(m, 0)) {
                // ippFirstAttribute/ippNextAttribute keep a cursor in `col`;
                // walking `sub` uses its own, so this nesting is safe.
                flatten(sub, key + ".", out);
            }
        } else if (ippGetCount(m) > 0) {
            out[key] = value_text(m, 0);
        }
    }
}

}  // namespace

core::Attrs query(const std::string& queue, std::string* error) {
    core::Attrs a;
    char uri[1024];
    httpAssembleURIf(HTTP_URI_CODING_ALL, uri, sizeof uri, "ipp", nullptr, "localhost", ippPort(),
                     "/printers/%s", queue.c_str());
    ipp_t* req = ippNewRequest(IPP_OP_GET_PRINTER_ATTRIBUTES);
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, uri);
    static const char* const kWanted[] = {"all", "media-col-database"};
    ippAddStrings(req, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes", 2, nullptr, kWanted);

    ipp_t* resp = cupsDoRequest(CUPS_HTTP_DEFAULT, req, "/");   // frees req
    if (!resp || cupsLastError() > IPP_STATUS_OK_EVENTS_COMPLETE) {
        if (error) *error = cupsLastErrorString();
        if (resp) ippDelete(resp);
        return a;
    }
    for (ipp_attribute_t* at = ippFirstAttribute(resp); at; at = ippNextAttribute(resp)) {
        const char* n = ippGetName(at);
        if (!n || ippGetGroupTag(at) != IPP_TAG_PRINTER) continue;
        const std::string name = n;
        if (ippGetValueTag(at) == IPP_TAG_BEGIN_COLLECTION) {
            if (name != "media-col-database") continue;
            for (int i = 0; i < ippGetCount(at); ++i) {
                std::map<std::string, std::string> flat;
                if (ipp_t* c = ippGetCollection(at, i)) flatten(c, "", flat);
                a.media_cols.push_back(std::move(flat));
            }
            continue;
        }
        auto& v = a.values[name];
        for (int i = 0; i < ippGetCount(at); ++i) v.push_back(value_text(at, i));
    }
    ippDelete(resp);
    if (a.values["printer-name"].empty()) a.values["printer-name"] = {queue};
    return a;
}

Lookup list_printers() {
    Lookup out;
    cups_dest_t* dests = nullptr;
    const int n = cupsGetDests2(CUPS_HTTP_DEFAULT, &dests);
    if (n <= 0) {
        if (cupsLastError() > IPP_STATUS_OK_EVENTS_COMPLETE) out.error = cupsLastErrorString();
        cupsFreeDests(n, dests);
        return out;
    }
    for (int i = 0; i < n; ++i) {
        if (dests[i].instance) continue;   // lpoptions instances share the queue's facts
        std::string err;
        auto attrs = query(dests[i].name, &err);
        auto f = core::facts_from(attrs);
        f.name = dests[i].name;
        f.is_default = dests[i].is_default;
        if (!err.empty() && f.state.empty()) f.state_message = "CUPS did not answer: " + err;
        out.printers.push_back(std::move(f));
    }
    cupsFreeDests(n, dests);
    std::stable_partition(out.printers.begin(), out.printers.end(),
                          [](const core::PrinterFacts& f) { return f.is_default; });
    if (auto lg = log::get(log::Area::App)) lg->info("cups: {} printer(s)", out.printers.size());
    return out;
}

int print_file(const std::string& queue, const std::string& path, const std::string& title,
               const std::vector<std::pair<std::string, std::string>>& options, std::string& error) {
    int n = 0;
    cups_option_t* opts = nullptr;
    for (const auto& [k, v] : options) n = cupsAddOption(k.c_str(), v.c_str(), n, &opts);
    const int job = cupsPrintFile2(CUPS_HTTP_DEFAULT, queue.c_str(), path.c_str(), title.c_str(), n, opts);
    cupsFreeOptions(n, opts);
    if (job == 0) error = cupsLastErrorString();
    if (auto lg = log::get(log::Area::App)) {
        std::string o;
        for (const auto& [k, v] : options) o += " " + k + "=" + v;
        if (job) lg->info("cups: job {} -> {}:{}", job, queue, o);
        else     lg->warn("cups: {} refused the job: {}", queue, error);
    }
    return job;
}

}  // namespace pmgr::cups
