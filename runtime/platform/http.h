#pragma once
// HTTPS GET for the mod browser (Windows: WinHTTP; Linux: the system's libcurl, loaded when
// first needed). runtime/net/http.h builds its downloads on it.
#include "../net/http.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>

// A part of the body (a ranged GET): bytes first..last, both included. The server must
// answer 206 with that range; an answer with the whole body (200: the server ignores ranges)
// clears acceptsRanges and fails. progress->total is left alone (it is the whole file's).
struct HttpRange
{
    uint64_t first = 0, last = 0;
    uint64_t total = 0;          // out: the full size (Content-Range), 0 if not given
    std::string effectiveUrl;    // out: the address after redirects
    bool acceptsRanges = true;   // out
};

// GET url (redirects followed, never from https to http), passing the body to sink in
// pieces; false with a message on failure, a non-200 status (206 with range), a body over
// maxBytes (by its Content-Length or while reading), a sink that returned false or
// progress->cancel.
bool Http_Fetch(const std::string& url, const std::function<bool(const uint8_t*, size_t)>& sink, std::string& error,
                HttpProgress* progress, uint64_t maxBytes, HttpRange* range = nullptr);

// "bytes 0-1023/4096" (a Content-Range value): the range and the full size
bool Http_ParseContentRange(const std::string& value, uint64_t& first, uint64_t& last, uint64_t& total);
