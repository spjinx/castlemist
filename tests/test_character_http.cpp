/// @file
/// @brief Tests for the character layer's HTTP seam (http.h): URL encoding and
///        the fake client the API tests are built on. WinHttpClient itself only
///        asks this PC here (127.0.0.1): no automated test touches the network.

#include "test_framework.h"

#include "fake_http.h"

#include <winsock2.h>

#include <atomic>
#include <string>
#include <thread>

using namespace castlemist::character;

CM_TEST(http, url_encode_utf8_and_space) {
    CHECK_EQ(url_encode("\xC3\x9E\xC3\xB3rr Sk\xC3\xBD" "fa\xC3\xB0ir"),
             std::string("%C3%9E%C3%B3rr%20Sk%C3%BD" "fa%C3%B0ir"));
    CHECK_EQ(url_encode("A-z_0.~"), std::string("A-z_0.~"));
    CHECK_EQ(url_encode("a/b?c&d"), std::string("a%2Fb%3Fc%26d"));
}

CM_TEST(http, fake_records_headers) {
    FakeHttpClient fake;
    fake.routes["https://x/y"] = {200, "[]", ""};
    HttpResponse r = fake.get("https://x/y", {{"Authorization", "Bearer K"}});
    CHECK_EQ(r.status, 200);
    CHECK_EQ(fake.calls.size(), size_t{1});
    CHECK_EQ(fake.calls[0].first, std::string("https://x/y"));
    CHECK_EQ(fake.calls[0].second[0].second, std::string("Bearer K"));
    CHECK_EQ(fake.get("https://nope", {}).status, 404);
}

namespace {

/// A web server on this PC that gives every request the same answer and keeps what it was asked.
struct LocalServer {
    SOCKET at = INVALID_SOCKET;
    int port = 0;
    std::string answer, asked;
    std::thread work;

    LocalServer() {
        WSADATA d;
        WSAStartup(MAKEWORD(2, 2), &d);
        at = socket(AF_INET, SOCK_STREAM, 0);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int n = sizeof a;
        if (bind(at, reinterpret_cast<sockaddr*>(&a), n) == 0 && listen(at, 4) == 0 &&
            getsockname(at, reinterpret_cast<sockaddr*>(&a), &n) == 0)
            port = ntohs(a.sin_port);
    }
    std::string url() const { return "http://127.0.0.1:" + std::to_string(port) + "/"; }
    void start(std::string with) {
        answer = std::move(with);
        work = std::thread([this] {
            for (;;) {
                const SOCKET s = accept(at, nullptr, nullptr);
                if (s == INVALID_SOCKET) return;
                char buf[2048];
                for (std::string head; head.find("\r\n\r\n") == std::string::npos;) {
                    const int got = recv(s, buf, sizeof buf, 0);
                    if (got <= 0) break;
                    head.append(buf, static_cast<size_t>(got));
                    asked.append(buf, static_cast<size_t>(got));
                }
                send(s, answer.data(), static_cast<int>(answer.size()), 0);
                shutdown(s, SD_SEND);
                closesocket(s);
            }
        });
    }
    void stop() {
        closesocket(at);
        if (work.joinable()) work.join();
        WSACleanup();
    }
};

} // namespace

// A key is for the site that was asked: a redirect must not carry it to another one.
CM_TEST(http, a_key_does_not_follow_a_redirect) {
    LocalServer first, second;
    CHECK(first.port && second.port);
    second.start("HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\n[]");
    first.start("HTTP/1.1 302 Found\r\nLocation: " + second.url() + "\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
    WinHttpClient http;
    const HttpResponse with_key = http.get(first.url(), {{"Authorization", "Bearer made-up"}});
    const HttpResponse without = http.get(first.url(), {});
    first.stop();
    second.stop();
    CHECK(first.asked.find("Bearer made-up") != std::string::npos);
    CHECK_EQ(with_key.status, 302);
    CHECK_EQ(without.status, 200);
    CHECK(second.asked.find("GET /") != std::string::npos);
    CHECK(second.asked.find("made-up") == std::string::npos);
}
