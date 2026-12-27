// The media type of a file, from its extension (Spring's MediaTypeFactory).
#pragma once

#include <coil/runtime.hpp>

namespace coil {
namespace web {

inline const char *media_type_for(const String &filename) {
    static const struct {
        const char *extension, *type;
    } types[] = {
        {"aac", "audio/aac"},          {"avif", "image/avif"},        {"css", "text/css"},
        {"gif", "image/gif"},          {"htm", "text/html"},          {"html", "text/html"},
        {"ico", "image/x-icon"},       {"jpeg", "image/jpeg"},        {"jpg", "image/jpeg"},
        {"js", "text/javascript"},     {"json", "application/json"},  {"m3u8", "application/vnd.apple.mpegurl"},
        {"m4a", "audio/mp4"},          {"m4v", "video/mp4"},          {"mjs", "text/javascript"},
        {"mkv", "video/x-matroska"},   {"mov", "video/quicktime"},    {"mp3", "audio/mpeg"},
        {"mp4", "video/mp4"},          {"ogg", "audio/ogg"},          {"pdf", "application/pdf"},
        {"png", "image/png"},          {"srt", "application/x-subrip"}, {"svg", "image/svg+xml"},
        {"ts", "video/mp2t"},          {"txt", "text/plain"},         {"vtt", "text/vtt"},
        {"wasm", "application/wasm"},  {"wav", "audio/wav"},          {"webm", "video/webm"},
        {"webp", "image/webp"},        {"woff", "font/woff"},         {"woff2", "font/woff2"},
        {"xml", "application/xml"},    {"zip", "application/zip"},
    };
    std::size_t dot = filename.rfind('.');
    if (dot != String::npos) {
        String extension = filename.substr(dot + 1);
        for (char &c : extension) {
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        }
        for (const auto &t : types) {
            if (extension == t.extension) return t.type;
        }
    }
    return "application/octet-stream";
}

} // namespace web
} // namespace coil
