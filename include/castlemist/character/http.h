#ifndef CASTLEMIST_CHARACTER_HTTP_H
#define CASTLEMIST_CHARACTER_HTTP_H

// The character layer's one network seam. Production uses WinHttpClient; tests
// substitute an in-memory client, so nothing automated ever goes online.

#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace castlemist::character {

using Headers = std::vector<std::pair<std::string, std::string>>;

/// `status == 0` means the request never completed (DNS, TLS, timeout...):
/// `error` then says why. `error` never contains request headers.
struct HttpResponse {
    int status = 0;
    std::string body;
    std::string error;
};

class HttpClient {
public:
    virtual ~HttpClient() = default;
    virtual HttpResponse get(const std::string& url, const Headers& headers) = 0;
};

/// How a WinHttpClient asks. The defaults are what the GW2 API calls use.
struct HttpRules {
    std::string agent = "castlemist";  ///< the User-Agent
    int timeout_ms = 15000;            ///< for each of resolve, connect, send and receive
    int total_ms = 0;                  ///< reading the answer stops after this long; 0 = no limit
    size_t max_body = 0;               ///< a longer answer is a failure; 0 = no limit
    /// No redirect is followed, no cookie is kept or sent, and no sign-in is offered to a
    /// server or a proxy: a request that must say nothing about the user.
    bool anonymous = false;
};

/// GET over WinHTTP, by its HttpRules.
class WinHttpClient final : public HttpClient {
public:
    WinHttpClient() = default;
    explicit WinHttpClient(HttpRules rules) : rules_(std::move(rules)) {}
    HttpResponse get(const std::string& url, const Headers& headers) override;

private:
    HttpRules rules_;
};

/// RFC 3986 percent-encoding of UTF-8 bytes: A-Z a-z 0-9 - . _ ~ pass through,
/// every other byte becomes %XX (uppercase hex).
std::string url_encode(std::string_view utf8);

} // namespace castlemist::character

#endif // CASTLEMIST_CHARACTER_HTTP_H
