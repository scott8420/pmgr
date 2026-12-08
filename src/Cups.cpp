#include "Cups.hpp"
#include <cups/ppd.h>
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
    case IPP_TAG_RANGE: {   // s043: custom size limits in media-col-database
        int hi = 0;
        const int lo = ippGetRange(attr, i, &hi);
        return std::to_string(lo) + "-" + std::to_string(hi);
    }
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

// s041: a network printer CUPS found by itself (DNS-SD, "driverless") is
// only a name until something asks CUPS for its details: there is no queue,
// no PPD and no `lpstat -v` line, so Get-Printer-Attributes on it fails and
// pmgr saw no sizes, no sources, nothing to calibrate (Scott's Epson).
// cupsCopyDestInfo makes CUPS set the queue up, as lpoptions does. Returns
// true when the queue was one of those.
static bool make_ready(const std::string& queue) {
    cups_dest_t* d = cupsGetNamedDest(CUPS_HTTP_DEFAULT, queue.c_str(), nullptr);
    if (!d) return false;
    const bool temporary = !cupsGetOption("printer-uri-supported", d->num_options, d->options);
    if (temporary)
        if (cups_dinfo_t* info = cupsCopyDestInfo(CUPS_HTTP_DEFAULT, d)) cupsFreeDestInfo(info);
    cupsFreeDests(1, d);
    if (temporary)
        if (auto lg = log::get(log::Area::App)) lg->info("cups: set up on-demand queue {}", queue);
    return temporary;
}

core::Attrs query(const std::string& queue, std::string* error) {
    core::Attrs a;
    a.temporary = make_ready(queue);   // s041
    char uri[1024];
    httpAssembleURIf(HTTP_URI_CODING_ALL, uri, sizeof uri, "ipp", nullptr, "localhost", ippPort(),
                     "/printers/%s", queue.c_str());
    ipp_t* req = ippNewRequest(IPP_OP_GET_PRINTER_ATTRIBUTES);
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, uri);
    static const char* const kWanted[] = {"all", "media-col-database"};
    ippAddStrings(req, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes", 2, nullptr, kWanted);

    ipp_t* resp = cupsDoRequest(CUPS_HTTP_DEFAULT, req, "/");   // frees req
    if (!resp || cupsLastError() > IPP_STATUS_OK_EVENTS_COMPLETE) {
        a.error = cupsLastErrorString();
        if (error) *error = a.error;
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

    // s012: the PPD, where the queue has one: it is the only place that says
    // which dpi Draft / Normal / High mean (HWResolution). cupsGetPPD2 is
    // deprecated in favour of IPP, which does not carry that mapping.
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
    if (const char* file = cupsGetPPD2(CUPS_HTTP_DEFAULT, queue.c_str())) {
        const std::string path = file;
        if (std::FILE* fp = std::fopen(path.c_str(), "rb")) {
            char buf[8192];
            std::size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, fp)) > 0 && a.ppd.size() < (4u << 20)) a.ppd.append(buf, n);
            std::fclose(fp);
        }
        std::remove(path.c_str());
    }
#pragma GCC diagnostic pop

    // s012: ask the printer itself what it can do, when the queue points at it
    // over IPP. A queue can be set up lower than the printer (Scott's Brother
    // queue said 300 dpi; the printer says 600). Three seconds, then give up.
    const std::string dev = a.first("device-uri");
    if (dev.rfind("ipp://", 0) == 0 || dev.rfind("ipps://", 0) == 0) {
        char scheme[32], user[256], host[256], resource[1024];
        int port = 0;
        if (httpSeparateURI(HTTP_URI_CODING_ALL, dev.c_str(), scheme, sizeof scheme, user, sizeof user, host,
                            sizeof host, &port, resource, sizeof resource) >= HTTP_URI_STATUS_OK) {
            const http_encryption_t enc = std::string(scheme) == "ipps" ? HTTP_ENCRYPTION_ALWAYS : HTTP_ENCRYPTION_IF_REQUESTED;
            if (http_t* http = httpConnect2(host, port, nullptr, AF_UNSPEC, enc, 1, 3000, nullptr)) {
                ipp_t* dreq = ippNewRequest(IPP_OP_GET_PRINTER_ATTRIBUTES);
                ippAddString(dreq, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, dev.c_str());
                static const char* const kDev[] = {"printer-resolution-supported", "printer-resolution-default"};
                ippAddStrings(dreq, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes", 2, nullptr, kDev);
                if (ipp_t* dresp = cupsDoRequest(http, dreq, resource)) {
                    for (const char* k : kDev)
                        if (auto* at = ippFindAttribute(dresp, k, IPP_TAG_RESOLUTION)) {
                            auto& v = a.values[std::string("device.") + k];
                            for (int i = 0; i < ippGetCount(at); ++i) v.push_back(value_text(at, i));
                        }
                    ippDelete(dresp);
                }
                httpClose(http);
            }
        }
    }
    return a;
}

Lookup list_printers(const std::function<void(const std::string&, int, int)>& progress) {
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
        if (progress) progress(dests[i].name, i + 1, n);   // s044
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

JobStatus job_status(int job_id) {
    JobStatus st;
    char uri[256];
    std::snprintf(uri, sizeof uri, "ipp://localhost/jobs/%d", job_id);
    ipp_t* req = ippNewRequest(IPP_OP_GET_JOB_ATTRIBUTES);
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_URI, "job-uri", nullptr, uri);
    ippAddString(req, IPP_TAG_OPERATION, IPP_TAG_NAME, "requesting-user-name", nullptr, cupsUser());
    static const char* const kWanted[] = {"job-state", "job-state-reasons", "job-state-message",
                                          "job-printer-state-message", "job-printer-uri"};
    ippAddStrings(req, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes", 5, nullptr, kWanted);
    ipp_t* resp = cupsDoRequest(CUPS_HTTP_DEFAULT, req, "/");
    if (!resp || cupsLastError() > IPP_STATUS_OK_EVENTS_COMPLETE) {
        st.error = cupsLastErrorString();
        if (resp) ippDelete(resp);
        return st;
    }
    if (auto* a = ippFindAttribute(resp, "job-state", IPP_TAG_ENUM))
        st.state = ippEnumString("job-state", ippGetInteger(a, 0));
    if (auto* a = ippFindAttribute(resp, "job-state-reasons", IPP_TAG_KEYWORD))
        for (int i = 0; i < ippGetCount(a); ++i) {
            const std::string r = ippGetString(a, i, nullptr);
            if (r != "none") st.reasons.push_back(r);
        }
    for (const char* k : {"job-state-message", "job-printer-state-message"})
        if (auto* a = ippFindAttribute(resp, k, IPP_TAG_ZERO))
            if (const char* s = ippGetString(a, 0, nullptr); s && *s && st.message.empty()) st.message = s;
    std::string printer_uri;
    if (auto* a = ippFindAttribute(resp, "job-printer-uri", IPP_TAG_URI)) printer_uri = ippGetString(a, 0, nullptr);
    ippDelete(resp);
    // A job waiting on a stopped queue carries no reason of its own, so ask the queue.
    if (!printer_uri.empty() && (st.state == "pending" || st.state == "held")) {
        ipp_t* preq = ippNewRequest(IPP_OP_GET_PRINTER_ATTRIBUTES);
        ippAddString(preq, IPP_TAG_OPERATION, IPP_TAG_URI, "printer-uri", nullptr, printer_uri.c_str());
        static const char* const kPrinter[] = {"printer-state", "printer-state-message"};
        ippAddStrings(preq, IPP_TAG_OPERATION, IPP_TAG_KEYWORD, "requested-attributes", 2, nullptr, kPrinter);
        if (ipp_t* p = cupsDoRequest(CUPS_HTTP_DEFAULT, preq, "/")) {
            if (auto* a = ippFindAttribute(p, "printer-state", IPP_TAG_ENUM))
                st.printer_stopped = ippGetInteger(a, 0) == IPP_PSTATE_STOPPED;
            if (auto* a = ippFindAttribute(p, "printer-state-message", IPP_TAG_TEXT))
                if (const char* m = ippGetString(a, 0, nullptr)) st.printer_message = m;
            ippDelete(p);
        }
    }
    return st;
}

bool cancel_job(const std::string& queue, int job_id, std::string& error) {
    if (cupsCancelJob2(CUPS_HTTP_DEFAULT, queue.c_str(), job_id, 0) == IPP_STATUS_OK) return true;
    error = cupsLastErrorString();
    return false;
}

int print_file(const std::string& queue, const std::string& path, const std::string& title,
               const std::vector<std::pair<std::string, std::string>>& options, std::string& error) {
    int n = 0;
    cups_option_t* opts = nullptr;
    for (const auto& [k, v] : options) n = cupsAddOption(k.c_str(), v.c_str(), n, &opts);
    make_ready(queue);   // s041: an on-demand queue may have been taken down since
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
