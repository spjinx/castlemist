/// @file
/// @brief The texts of a chat link (castlemist/format/chat_link_texts.h).

#include "castlemist/format/chat_link_texts.h"

#include "castlemist/format/strs_keys.h"

#include <windows.h>

#include <exception>
#include <map>
#include <string_view>

namespace castlemist::chat {

namespace {
std::string utf8(const std::wstring& w) {
    const int n = w.empty() ? 0 : WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? static_cast<size_t>(n) : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
} // namespace

std::vector<TextAnswer> read_texts(const cmap::TextSource& source, const std::vector<TextAsk>& asks) {
    std::vector<TextAnswer> out;
    std::map<uint32_t, std::vector<uint8_t>> files;
    const uint32_t per_file = source.manifest.per_file;
    for (const TextAsk& ask : asks) {
        TextAnswer a;
        a.text = ask.text;
        const uint32_t file = ask.text && per_file ? source.manifest.file_of(ask.text, source.language) : 0;
        if (file && source.read) {
            auto it = files.find(file);
            if (it == files.end()) {
                std::vector<uint8_t> bytes;
                try {
                    bytes = source.read(file);
                } catch (const std::exception&) {   // Missing
                }
                it = files.emplace(file, std::move(bytes)).first;
            }
            const std::vector<uint8_t>& bytes = it->second;
            const uint32_t index = ask.text % per_file;
            const long long base = static_cast<long long>(ask.text) - index;
            const skeys::PastedKey tried = skeys::try_pasted_key(bytes.data(), bytes.size(), base, index, ask.key);
            a.by_link = tried == skeys::PastedKey::Opened;
            a.bad_key = ask.key && tried == skeys::PastedKey::DoesNotOpen;
            if (tried == skeys::PastedKey::Blank) {
                a.state = TextAnswer::State::Blank;
            } else if (tried != skeys::PastedKey::NoText) {
                a.words = utf8(skeys::decode_record_text(bytes.data(), bytes.size(), base, index));
                a.state = a.words.empty() ? TextAnswer::State::Locked : TextAnswer::State::Open;
            }
        }
        out.push_back(std::move(a));
    }
    return out;
}

std::vector<ItemKey> item_keys(const Decoded& link, const std::function<uint32_t(ItemText)>& text_of) {
    std::vector<ItemKey> out;
    size_t next = 0;
    for (size_t i = 0; i < kItemTexts && next < link.key_values.size(); ++i) {
        if (!(link.item_keys >> i & 1)) continue;
        const auto what = static_cast<ItemText>(i);
        if (const uint32_t text = text_of(what)) out.push_back({what, {text, link.key_values[next++]}});
    }
    return out;
}

std::string key_words(ItemText what, const TextAnswer& a) {
    const std::string name = item_text_name(what);
    if (a.bad_key) return "The link has a key for " + name + ", but it does not fit.";
    if (a.state == TextAnswer::State::Blank) return "The link has a key for " + name + ", but the game has no words there.";
    if (a.state != TextAnswer::State::Open) return "The link has a key for " + name + ", but that text could not be read.";
    if (!a.by_link) return "The link has a key for " + name + ". It was open already.";
    std::string words = plain_text(a.words);
    for (char& c : words)
        if (c == '\n') c = ' ';
    return "The link opened " + name + ": " + words + (words.ends_with('.') ? "" : ".");
}

std::string plain_text(const std::string& stored) {
    std::string out;
    const std::string_view in = stored;
    for (size_t i = 0; i < in.size();) {
        const std::string_view rest = in.substr(i);
        if (rest.starts_with("<br>")) {
            out += '\n';
            i += 4;
            continue;
        }
        if (rest.starts_with("<c=") || rest.starts_with("</c>"))
            if (const size_t end = rest.find('>'); end != std::string_view::npos) {
                i += end + 1;
                continue;
            }
        if (rest.starts_with("[lbracket]") || rest.starts_with("[rbracket]")) {
            out += rest[1] == 'l' ? '[' : ']';
            i += 10;
            continue;
        }
        if (rest[0] == '[') {   // "[s]", "[an]": other forms of the word
            size_t end = 1;
            while (end < rest.size() && rest[end] >= 'a' && rest[end] <= 'z') ++end;
            if (end > 1 && end <= 4 && end < rest.size() && rest[end] == ']') {
                i += end + 1;
                continue;
            }
        }
        if (rest[0] != '\r') out += rest[0];
        ++i;
    }
    return out;
}

} // namespace castlemist::chat
