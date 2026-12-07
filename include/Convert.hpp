#pragma once
// Convert.hpp -- s007: everything that is not already a PDF or an image
// becomes a PDF first, then goes down the one exact-size path (CONCEPT.md,
// requirement 1).
//
//   Plain text  -> pmgr lays it out itself (Pango + Cairo): Letter pages,
//                  1 in margins, 11 pt, wrapped -- fast, no dependency.
//   RTF, ODT, DOC, DOCX -> headless LibreOffice (`soffice --convert-to pdf`),
//                  if it is installed. Seconds, so call it off the UI thread.

#include <string>

namespace pmgr::convert {

enum class Kind { Pdf, Image, Text, Office, Unknown };

Kind kind_of(const std::string& path);            // by content type, then extension

// Each writes a PDF to `out` and returns "" or what went wrong.
std::string text_to_pdf(const std::string& in, const std::string& out);
std::string office_to_pdf(const std::string& in, const std::string& out);   // blocking

bool have_office();                                // soffice / libreoffice on PATH

}  // namespace pmgr::convert
