/// @file
/// @brief Tests for the text behind the shell's text viewer
///        (castlemist/ui/shell_text.h): the document (line ends, the show and
///        highlight limits, bad bytes), the language picked, the coloured spans of
///        each language, the rows for a width, and what a selection copies.
///
/// No Slint and no window here. The viewer itself is shown on real files by the
/// shell tour (CASTLEMIST_SHELL_TOUR_VIEWS).

#include "test_framework.h"

#include "castlemist/core/text.h"
#include "castlemist/ui/shell_text.h"

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <iterator>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace shell = castlemist::ui::shell;
using shell::TextLang;
using shell::TextTone;

namespace {

std::shared_ptr<const shell::TextDocument> plain(std::string_view text) {
    shell::TextOptions o;
    o.detect = false;
    return shell::TextDocument::build(text, o);
}

/// The text of the first span of @p tone in @p text read as @p lang, or "<none>".
std::string first_of(std::string_view text, TextLang lang, TextTone tone) {
    for (const shell::TextToken& t : shell::text_highlight(text, lang))
        if (t.tone == tone) return std::string(text.substr(t.start, t.length));
    return "<none>";
}

/// Every span of @p tone, joined with '|'.
std::string all_of(std::string_view text, TextLang lang, TextTone tone) {
    std::string out;
    for (const shell::TextToken& t : shell::text_highlight(text, lang))
        if (t.tone == tone) out += (out.empty() ? "" : "|") + std::string(text.substr(t.start, t.length));
    return out;
}

/// The tone of the span that covers the first @p needle in @p text.
TextTone tone_at(std::string_view text, TextLang lang, std::string_view needle) {
    const size_t at = text.find(needle);
    if (at == std::string_view::npos) return TextTone::Count;
    for (const shell::TextToken& t : shell::text_highlight(text, lang))
        if (t.start <= at && at < t.start + t.length) return t.tone;
    return TextTone::Plain;
}

/// Every span but the punctuation as a letter for its tone and its text: "K<var> N<1>".
std::string spans(std::string_view text, TextLang lang) {
    static constexpr char kLetter[] = "PCSNKTAUMVHL";   // by TextTone; T a name (a tag), A an attribute
    static_assert(sizeof(kLetter) == static_cast<size_t>(TextTone::Count) + 1);
    std::string out;
    for (const shell::TextToken& t : shell::text_highlight(text, lang)) {
        if (t.tone == TextTone::Punct) continue;
        if (!out.empty()) out += ' ';
        out += kLetter[static_cast<int>(t.tone)];
        out += "<" + std::string(text.substr(t.start, t.length)) + ">";
    }
    return out;
}

bool ascending(const std::vector<shell::TextToken>& tokens, size_t size) {
    uint32_t end = 0;
    for (const shell::TextToken& t : tokens) {
        if (t.start < end || t.length == 0 || t.start + t.length > size) return false;
        end = t.start + t.length;
    }
    return true;
}

std::string row_text(const shell::TextRowView& r) {
    std::string out;
    for (const shell::TextRun& run : r.runs) out += run.text;
    return out;
}

// ---------------------------------------------------------------- document --

CM_TEST(shell_text, line_ends_are_normalised_and_lines_found) {
    const auto doc = plain("one\r\ntwo\rthree\n\nfive");
    CHECK_EQ(doc->text(), std::string("one\ntwo\nthree\n\nfive"));
    CHECK_EQ(doc->line_count(), size_t(5));
    CHECK_EQ(doc->text().substr(doc->line_start(2), doc->line_end(2) - doc->line_start(2)), std::string("three"));
    CHECK_EQ(doc->line_start(3), doc->line_end(3));
    CHECK_EQ(doc->total_chars(), size_t(19));
    CHECK_FALSE(doc->truncated());
    CHECK_EQ(doc->note(), std::string());
}

CM_TEST(shell_text, an_empty_text_is_one_empty_line) {
    const auto doc = plain("");
    CHECK_EQ(doc->line_count(), size_t(1));
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    CHECK_EQ(layout.rows.size(), size_t(1));
    CHECK_EQ(shell::text_row(*doc, layout, 0, true).cols, 0);
}

CM_TEST(shell_text, utf16_reads_as_the_same_document_as_utf8) {
    const auto a = shell::TextDocument::build(std::wstring_view(L"héllo 中\r\nx"));
    const auto b = shell::TextDocument::build(std::string_view("h\xC3\xA9llo \xE4\xB8\xAD\nx"));
    CHECK_EQ(a->text(), b->text());
    CHECK_EQ(a->total_chars(), size_t(9));
    // A surrogate pair is one character; a lone surrogate becomes U+FFFD.
    const wchar_t pair[] = {0xD83D, 0xDE00, 0xD800, L'a', 0};
    const auto c = shell::TextDocument::build(std::wstring_view(pair));
    CHECK_EQ(c->text(), std::string("\xF0\x9F\x98\x80\xEF\xBF\xBD" "a"));
    CHECK_EQ(c->total_chars(), size_t(3));
}

CM_TEST(shell_text, bytes_that_are_not_utf8_become_replacement_characters) {
    // A stray continuation byte, a truncated form at the end, an overlong '/', a NUL.
    const std::string raw = std::string("a\x80" "b\xC0\xAF" "c") + std::string(1, '\0') + "d\xE4\xB8";
    const auto doc = plain(raw);
    CHECK_EQ(doc->text(), std::string("a\xEF\xBF\xBD" "b\xEF\xBF\xBD\xEF\xBF\xBD" "c\xEF\xBF\xBD" "d\xEF\xBF\xBD\xEF\xBF\xBD"));
    // And a byte order mark is not text.
    CHECK_EQ(plain("\xEF\xBB\xBFhi")->text(), std::string("hi"));
}

CM_TEST(shell_text, the_show_limit_cuts_and_says_so) {
    shell::TextOptions o;
    o.detect = false;
    o.show_limit = 10;
    const auto doc = shell::TextDocument::build(std::string_view("0123456789abcdefghij\nmore"), o);
    CHECK_EQ(doc->text(), std::string("0123456789"));
    CHECK(doc->truncated());
    CHECK_EQ(doc->shown_chars(), size_t(10));
    CHECK_EQ(doc->total_chars(), size_t(25));
    CHECK_EQ(doc->note(), std::string("Showing the first 10 of 25 characters"));
    // The limit counts characters, not bytes: ten two-byte letters are all shown.
    std::string accents;
    for (int i = 0; i < 10; ++i) accents += "\xC3\xA9";
    CHECK_FALSE(shell::TextDocument::build(std::string_view(accents), o)->truncated());
}

CM_TEST(shell_text, past_the_highlight_limit_the_text_is_plain_and_says_so) {
    shell::TextOptions o;
    o.highlight_limit = 20;
    const std::string css = ".a { color: red; }\n.b { color: blue; }\n";
    const auto big = shell::TextDocument::build(std::string_view(css), o);
    CHECK(big->lang() == TextLang::Css);
    CHECK(big->too_large_to_highlight());
    CHECK_FALSE(big->highlighted());
    CHECK(big->tokens().empty());
    o.highlight_limit = 1000;
    const auto small = shell::TextDocument::build(std::string_view(css), o);
    CHECK(small->highlighted());
    CHECK_FALSE(small->tokens().empty());
    // Read as another language on request, and as none.
    CHECK(small->with_lang(TextLang::Plain)->tokens().empty());
    CHECK_FALSE(small->with_lang(TextLang::Plain)->highlighted());
    CHECK(small->with_lang(TextLang::JavaScript)->lang() == TextLang::JavaScript);
    CHECK_EQ(small->with_lang(TextLang::JavaScript)->text(), small->text());
}

CM_TEST(shell_text, counts_are_grouped_by_thousands) {
    CHECK_EQ(shell::text_count(0), std::string("0"));
    CHECK_EQ(shell::text_count(999), std::string("999"));
    CHECK_EQ(shell::text_count(1000), std::string("1,000"));
    CHECK_EQ(shell::text_count(10912345), std::string("10,912,345"));
}

// --------------------------------------------------------------- detection --

static TextLang detected_lang(std::string_view text) {
    return shell::TextDocument::build(text)->lang();
}

CM_TEST(shell_text, detects_each_language_from_what_it_looks_like) {
    CHECK(detected_lang("<?xml version=\"1.0\"?>\n<root/>") == TextLang::Xml);
    CHECK(detected_lang("\n  <!DOCTYPE html>\n<html><body></body></html>") == TextLang::Html);
    CHECK(detected_lang("<div class=\"a\">hi</div>") == TextLang::Html);
    CHECK(detected_lang("\xEF\xBB\xBF<html></html>") == TextLang::Html);
    CHECK(detected_lang("<?php\necho 'hi';\n") == TextLang::Php);
    CHECK(detected_lang("<html><?php echo $x; ?></html>") == TextLang::Php);
    CHECK(detected_lang("{\n  \"name\": \"x\",\n  \"n\": 3\n}") == TextLang::Json);
    CHECK(detected_lang("[1, 2, 3]") == TextLang::Json);
    CHECK(detected_lang("[{\"a\": null}]") == TextLang::Json);
    CHECK(detected_lang(".comboLine {\n    margin-top: 8px;\n    width: 330px;\n}\n#x a { float: right; }") == TextLang::Css);
    CHECK(detected_lang("@charset \"utf-8\";\nbody{margin:0;padding:0}") == TextLang::Css);
    CHECK(detected_lang("(function () {\n  var x = 1;\n  return x === 2;\n})();") == TextLang::JavaScript);
    CHECK(detected_lang("YUI.add('m', function (Y) { var a = Y.one('#b'); this.c = a; });") == TextLang::JavaScript);
    CHECK(detected_lang("package {\n  import flash.display.MovieClip;\n  public class A extends MovieClip {\n"
                           "    public function A():void { }\n  }\n}") == TextLang::ActionScript);
}

CM_TEST(shell_text, detects_json_from_the_full_utf8_payload) {
    shell::TextOptions options;
    options.show_limit = 10;
    const auto doc = shell::TextDocument::build(R"({"key":"a "quoted" value"})", options);
    CHECK(doc->truncated());
    CHECK(doc->lang() == TextLang::Json);
}

CM_TEST(shell_text, prose_reads_as_text_a_licence_or_a_document) {
    CHECK(detected_lang("") == TextLang::Text);
    CHECK(detected_lang("   \n\n") == TextLang::Text);
    CHECK(detected_lang("Copyright (c) 2010 Someone. Permission is hereby granted, free of charge, to any person "
                           "obtaining a copy of this software, to deal in the Software without restriction. A function "
                           "like this. We return to this. See the function list.") == TextLang::License);
    // An ini file starts with '[' too, and a note may hold a colon after a semicolon.
    CHECK(detected_lang("[settings]\nname=value\n") == TextLang::Text);
    CHECK(detected_lang("First; note: this is prose, not a style sheet.") == TextLang::Text);
    CHECK(detected_lang("1 < 2 and 3 > 2") == TextLang::Text);
    // A Markdown change history that quotes code is documentation.
    CHECK(detected_lang("Promise Change History\n======================\n\n3.11.0\n------\n\n"
                           "* Changed the value of `this` inside `then()` callbacks; `function(){ return x; }`.\n") ==
          TextLang::Documentation);
}

// Cases the archive's own texts showed (shell_text_dat): scripts whose object
// literals look like declarations, and minified scripts with ":void 0".
CM_TEST(shell_text, scripts_that_look_like_style_sheets_or_actionscript_stay_javascript) {
    CHECK(detected_lang("var ExampleData = {\n  menu: {\n    breakfasts: [\n      \"donuts\",\n    ],\n"
                           "    color: red;\n    width: 10px;\n    height: 2px;\n  }\n};\n") == TextLang::JavaScript);
    CHECK(detected_lang("YUI.add('autocomplete-test-data', function (Y) {\n  Y.TestData = {\n    a: 1;\n"
                           "    b: 2;\n    c: 3;\n  };\n});\n") == TextLang::JavaScript);
    CHECK(detected_lang("!function(){function e(e){return e&&\"object\"==typeof e?e.default:e}var t=n?a:void 0,"
                           "r={s:String,n:Number,b:Boolean};return t}();") == TextLang::JavaScript);
    // A selector with a dot is still a style sheet.
    CHECK(detected_lang("body.installer {\n    background-image: url(\"a.webp\");\n}\n") == TextLang::Css);
}

// --------------------------------------------------------------- languages --

CM_TEST(shell_text, css_colours_selectors_properties_values_and_comments) {
    const std::string css = "/* c */\n.comboLine a, #id {\n    margin-top: -8px;\n    color: #c62d2d;\n"
                            "    background: url(../a.webp) no-repeat !important;\n    font: \"Arial\";\n}\n";
    CHECK_EQ(first_of(css, TextLang::Css, TextTone::Comment), std::string("/* c */"));
    CHECK_EQ(all_of(css, TextLang::Css, TextTone::Name), std::string(".comboLine|a|#id|url"));
    CHECK_EQ(all_of(css, TextLang::Css, TextTone::Attribute), std::string("margin-top|color|background|font"));
    CHECK_EQ(all_of(css, TextLang::Css, TextTone::Number), std::string("-8px|#c62d2d"));
    CHECK_EQ(all_of(css, TextLang::Css, TextTone::String), std::string("../a.webp|\"Arial\""));
    CHECK_EQ(all_of(css, TextLang::Css, TextTone::Keyword), std::string("!important"));
    CHECK(tone_at(css, TextLang::Css, "no-repeat") == TextTone::Plain);
    CHECK(ascending(shell::text_highlight(css, TextLang::Css), css.size()));
}

CM_TEST(shell_text, css_groups_hold_rules_not_declarations) {
    const std::string css = "@media (max-width: 600px) { .a { width: 1px } }\n"
                            "@-webkit-keyframes blink { from { opacity: .8 } to { opacity: .6 } }\n.b{top:0}";
    CHECK_EQ(all_of(css, TextLang::Css, TextTone::Keyword), std::string("@media|@-webkit-keyframes"));
    // Inside the group `.a`, `from` and `to` are selectors; after it `.b` is one again.
    CHECK(tone_at(css, TextLang::Css, ".a") == TextTone::Name);
    CHECK(tone_at(css, TextLang::Css, "from") == TextTone::Name);
    CHECK(tone_at(css, TextLang::Css, ".b") == TextTone::Name);
    CHECK(tone_at(css, TextLang::Css, "opacity") == TextTone::Attribute);
    CHECK(tone_at(css, TextLang::Css, ".8") == TextTone::Number);
    CHECK(tone_at(css, TextLang::Css, "top") == TextTone::Attribute);
}

CM_TEST(shell_text, markup_colours_tags_attributes_values_comments_and_entities) {
    const std::string html = "<!DOCTYPE html>\n<!-- note -->\n<div class=\"a b\" id=x disabled>Tom &amp; Jerry</div><br/>";
    CHECK_EQ(all_of(html, TextLang::Html, TextTone::Meta), std::string("<!DOCTYPE html>|&amp;"));
    CHECK_EQ(first_of(html, TextLang::Html, TextTone::Comment), std::string("<!-- note -->"));
    CHECK_EQ(all_of(html, TextLang::Html, TextTone::Name), std::string("div|div|br"));
    CHECK_EQ(all_of(html, TextLang::Html, TextTone::Attribute), std::string("class|id|disabled"));
    CHECK_EQ(all_of(html, TextLang::Html, TextTone::String), std::string("\"a b\"|x"));
    CHECK(tone_at(html, TextLang::Html, "Tom") == TextTone::Plain);
    CHECK(ascending(shell::text_highlight(html, TextLang::Html), html.size()));
}

CM_TEST(shell_text, markup_colours_the_script_and_style_it_embeds) {
    const std::string html = "<style>.a { color: red; }</style>\n<script type=\"text/javascript\">var n = 12; // x\n"
                             "</script>\n<p>var is text here</p>";
    CHECK(tone_at(html, TextLang::Html, ".a") == TextTone::Name);
    CHECK(tone_at(html, TextLang::Html, "color") == TextTone::Attribute);
    CHECK(tone_at(html, TextLang::Html, "var n") == TextTone::Keyword);
    CHECK(tone_at(html, TextLang::Html, "12") == TextTone::Number);
    CHECK(tone_at(html, TextLang::Html, "// x") == TextTone::Comment);
    // After the script closes, the same word is plain text.
    CHECK(tone_at(html, TextLang::Html, "var is text") == TextTone::Plain);
    CHECK(ascending(shell::text_highlight(html, TextLang::Html), html.size()));
}

CM_TEST(shell_text, xml_declaration_and_cdata) {
    const std::string xml = "<?xml version=\"1.0\"?>\n<data><type Type=\"dword\">170</type><![CDATA[a < b]]></data>";
    CHECK_EQ(first_of(xml, TextLang::Xml, TextTone::Meta), std::string("<?xml version=\"1.0\"?>"));
    CHECK(tone_at(xml, TextLang::Xml, "Type=") == TextTone::Attribute);
    CHECK(tone_at(xml, TextLang::Xml, "\"dword\"") == TextTone::String);
    CHECK(tone_at(xml, TextLang::Xml, "a < b") == TextTone::String);
    CHECK(tone_at(xml, TextLang::Xml, "170") == TextTone::Plain);
}

CM_TEST(shell_text, javascript_colours_keywords_strings_numbers_calls_and_comments) {
    const std::string js = "// lead\nfunction go(a) {\n  var s = 'it\\'s', n = 0x1F + 1.5e-3;\n  /* block\n  */\n"
                           "  return callMe(s, `t ${n}`);\n}";
    CHECK_EQ(all_of(js, TextLang::JavaScript, TextTone::Comment), std::string("// lead|/* block\n  */"));
    CHECK_EQ(all_of(js, TextLang::JavaScript, TextTone::Keyword), std::string("function|var|return"));
    CHECK_EQ(all_of(js, TextLang::JavaScript, TextTone::String), std::string("'it\\'s'|`t |`"));
    CHECK_EQ(all_of(js, TextLang::JavaScript, TextTone::Number), std::string("0x1F|1.5e-3"));
    CHECK_EQ(all_of(js, TextLang::JavaScript, TextTone::Name), std::string("go|callMe"));
    CHECK(ascending(shell::text_highlight(js, TextLang::JavaScript), js.size()));
}

CM_TEST(shell_text, javascript_tells_a_regular_expression_from_a_division) {
    const std::string js = "var r = /a[/]b\\/c/gi, half = total / 2 / count; if (x) return /y/.test(z);";
    CHECK_EQ(all_of(js, TextLang::JavaScript, TextTone::String), std::string("/a[/]b\\/c/gi|/y/"));
    // The divisions are punctuation, and what they divide is not a string.
    CHECK(tone_at(js, TextLang::JavaScript, "2 /") == TextTone::Number);
    CHECK(tone_at(js, TextLang::JavaScript, "count") == TextTone::Plain);
}

CM_TEST(shell_text, an_unclosed_string_ends_with_its_line) {
    const std::string js = "var a = 'open\nvar b = 2;";
    CHECK_EQ(first_of(js, TextLang::JavaScript, TextTone::String), std::string("'open"));
    CHECK(tone_at(js, TextLang::JavaScript, "var b") == TextTone::Keyword);
}

CM_TEST(shell_text, json_tells_keys_from_values) {
    const std::string json = "{ \"name\" : \"x\", \"n\": -3.5e2, \"ok\": true, \"none\": null, \"list\": [\"a\"] }";
    CHECK_EQ(all_of(json, TextLang::Json, TextTone::Attribute), std::string("\"name\"|\"n\"|\"ok\"|\"none\"|\"list\""));
    CHECK_EQ(all_of(json, TextLang::Json, TextTone::String), std::string("\"x\"|\"a\""));
    CHECK_EQ(all_of(json, TextLang::Json, TextTone::Number), std::string("-3.5e2"));
    CHECK_EQ(all_of(json, TextLang::Json, TextTone::Keyword), std::string("true|null"));
    CHECK(ascending(shell::text_highlight(json, TextLang::Json), json.size()));
}

CM_TEST(shell_text, actionscript_has_its_own_keywords_and_types) {
    const std::string as = "package {\n  public class A extends B {\n    private var n:int = 3;\n"
                           "    override public function go():void { trace(\"x\"); }\n  }\n}";
    CHECK_EQ(all_of(as, TextLang::ActionScript, TextTone::Keyword),
             std::string("package|public|class|extends|private|var|int|override|public|function|void"));
    CHECK_EQ(all_of(as, TextLang::ActionScript, TextTone::Name), std::string("go|trace"));
    CHECK_EQ(first_of(as, TextLang::ActionScript, TextTone::String), std::string("\"x\""));
}

CM_TEST(shell_text, php_colours_its_blocks_and_the_markup_around_them) {
    const std::string php = "<html><?php\n# note\n$name = 'a';\nECHO strtoupper($name); // x\n?><b>bold</b></html>";
    CHECK_EQ(all_of(php, TextLang::Php, TextTone::Meta), std::string("<?php|?>"));
    CHECK_EQ(all_of(php, TextLang::Php, TextTone::Variable), std::string("$name|$name"));
    CHECK_EQ(all_of(php, TextLang::Php, TextTone::Comment), std::string("# note|// x"));
    CHECK_EQ(all_of(php, TextLang::Php, TextTone::Keyword), std::string("ECHO"));
    CHECK_EQ(all_of(php, TextLang::Php, TextTone::Name), std::string("html|strtoupper|b|b|html"));
    CHECK(ascending(shell::text_highlight(php, TextLang::Php), php.size()));
    // A file with no opening tag is code throughout.
    CHECK_EQ(all_of("$a = 1; return $a;", TextLang::Php, TextTone::Variable), std::string("$a|$a"));
}

CM_TEST(shell_text, plain_text_has_no_colours) {
    CHECK(shell::text_highlight("function x() { return 1; } http://a.com", TextLang::Plain).empty());
    // A plain text file only has its links.
    CHECK_EQ(spans("Run \"game.exe\" 12 times, function x() {}. See (http://localhost:8080/a_(b)), www.a.com. Not http:// or xhttp://b.",
                   TextLang::Text),
             std::string("L<http://localhost:8080/a_(b)> L<www.a.com>"));
}

CM_TEST(shell_text, scanners_end_on_any_cut_off_input) {
    // Every prefix of a text of each language: the spans stay ordered and inside it.
    const std::pair<TextLang, std::string> samples[] = {
        {TextLang::Css, "@media x { .a:hover > b { color: rgb(1, 2, 3) !important; background: url( \"a\" ); /* c */ } }"},
        {TextLang::Html, "<!DOCTYPE a><a b='c' d=e f><!-- x --><![CDATA[y]]>&lt;<script>var a = /x/;</script><style>a{b:c}</style><?pi ?></a>"},
        {TextLang::JavaScript, "var a = `x${1}` + 'y\\'' + /re[/]/g; /* c */ // d\nfoo(0x1f, 1e+3)"},
        {TextLang::Json, "{\"a\": [1, -2.5e3, true, null, \"x\\\"y\"], \"b\": {}}"},
        {TextLang::ActionScript, "package a { public class B { function c():void { var d:Number = 1 / 2; } } }"},
        {TextLang::Php, "<p a='<?= $c ?>'><?php $a = \"x $b\"; # c\n echo $a; ?></p><?= $b ?><script>a(<?php b() ?>)</script><?php <<<E\nx\nE; "},
        {TextLang::Xml, "<?xml version='1.0'?><a:b c='d'>&#xA0;<![CDATA[y]]></a:b>"},
        {TextLang::Documentation, "Title\n=====\n\n* a `b` [c](http://d.e) \n\n```\nx\n```\n# F\n\n    code\n1. www.g.h"},
        {TextLang::License, "THE LICENSE\n\n   1. Definitions.\n\nText http://a.b/c.\n\nName\n----\n"},
        {TextLang::Text, "see http://a.b/c(d) and mailto:x@y.z"},
    };
    for (const auto& [lang, text] : samples)
        for (size_t n = 0; n <= text.size(); ++n) {
            const std::string_view part(text.data(), n);
            CHECK(ascending(shell::text_highlight(part, lang), n));
        }
}

// -------------------------------------------------------------------- rows --

CM_TEST(shell_text, unwrapped_rows_are_the_lines) {
    const auto doc = plain("alpha\n\nbeta gamma");
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    CHECK_EQ(layout.rows.size(), size_t(3));
    CHECK_EQ(layout.max_cols, 10);
    CHECK_EQ(layout.wrap_cols, 0);
    const shell::TextRowView r0 = shell::text_row(*doc, layout, 0, true);
    CHECK_EQ(r0.number, std::string("1"));
    CHECK_EQ(row_text(r0), std::string("alpha"));
    CHECK_EQ(r0.cols, 5);
    CHECK_EQ(shell::text_row(*doc, layout, 1, true).cols, 0);
    CHECK_EQ(shell::text_row(*doc, layout, 2, true).number, std::string("3"));
    // Past the last row: nothing.
    CHECK(shell::text_row(*doc, layout, 3, true).runs.empty());
}

CM_TEST(shell_text, wrapping_breaks_at_a_space_in_the_second_half_else_mid_word) {
    const auto doc = plain("the quick brown fox jumps\nabcdefghijklmnopqrstuvwxyz");
    const shell::TextLayout layout = shell::text_layout(*doc, 12);
    std::vector<std::string> rows;
    for (size_t i = 0; i < layout.rows.size(); ++i) rows.push_back(row_text(shell::text_row(*doc, layout, i, false)));
    CHECK_EQ(rows.size(), size_t(6));
    if (rows.size() != 6) return;
    CHECK_EQ(rows[0], std::string("the quick "));
    CHECK_EQ(rows[1], std::string("brown fox "));
    CHECK_EQ(rows[2], std::string("jumps"));
    CHECK_EQ(rows[3], std::string("abcdefghijkl"));
    CHECK_EQ(rows[4], std::string("mnopqrstuvwx"));
    CHECK_EQ(rows[5], std::string("yz"));
    // Only a line's first row carries its number.
    CHECK_EQ(shell::text_row(*doc, layout, 0, false).number, std::string("1"));
    CHECK_EQ(shell::text_row(*doc, layout, 1, false).number, std::string());
    CHECK_EQ(shell::text_row(*doc, layout, 3, false).number, std::string("2"));
    CHECK(layout.max_cols <= 12);
    // Every byte of the text is in exactly one row.
    uint32_t at = 0;
    for (const shell::TextRowSpan& r : layout.rows) {
        CHECK(r.start == at || r.start == at + 1);  // + 1: the line end between two lines
        at = r.end;
    }
    CHECK_EQ(size_t(at), doc->text().size());
}

CM_TEST(shell_text, a_very_long_line_is_cut_into_rows_even_unwrapped) {
    const auto doc = plain(std::string(shell::kTextMaxRowCols * 2 + 10, 'x'));
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    CHECK_EQ(layout.rows.size(), size_t(3));
    CHECK_EQ(layout.max_cols, shell::kTextMaxRowCols);
    CHECK_FALSE(layout.rows[1].first);
    CHECK_EQ(shell::text_row(*doc, layout, 2, false).cols, 10);
}

CM_TEST(shell_text, tabs_move_to_the_next_stop_and_wide_characters_take_two_columns) {
    const auto doc = plain("a\tb\t\tc\n\xE4\xB8\xAD\xE6\x96\x87 ab e\xCC\x81");
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    const shell::TextRowView r0 = shell::text_row(*doc, layout, 0, false);
    CHECK_EQ(r0.runs.size(), size_t(3));
    if (r0.runs.size() == 3) {
        CHECK_EQ(r0.runs[0].col, 0);
        CHECK_EQ(r0.runs[1].col, 4);
        CHECK_EQ(r0.runs[2].col, 12);
        CHECK_EQ(r0.runs[2].text, std::string("c"));
    }
    CHECK_EQ(r0.cols, 13);
    // Two wide characters (4 columns), a space and "ab", a space, then e + a combining accent.
    const shell::TextRowView r1 = shell::text_row(*doc, layout, 1, false);
    CHECK_EQ(r1.cols, 9);
    CHECK_EQ(r1.runs.size(), size_t(2));
    if (r1.runs.size() == 2) {
        CHECK_EQ(r1.runs[0].text, std::string("\xE4\xB8\xAD\xE6\x96\x87"));
        CHECK_EQ(r1.runs[1].col, 4);
        CHECK_EQ(r1.runs[1].text, std::string(" ab e\xCC\x81"));
    }
    CHECK_EQ(shell::text_char_cols(U'a'), 1);
    CHECK_EQ(shell::text_char_cols(0x4E2D), 2);
    CHECK_EQ(shell::text_char_cols(0x301), 0);
    CHECK_EQ(shell::text_char_cols(0xFF21), 2);
}

CM_TEST(shell_text, rows_carry_the_colours_of_their_part_of_the_text) {
    shell::TextOptions o;
    o.detect = false;
    o.lang = TextLang::Css;
    const auto doc = shell::TextDocument::build(std::string_view("/* a\n   b */\n.x { top: 1px }"), o);
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    // A comment that runs over two lines colours both rows.
    const shell::TextRowView r1 = shell::text_row(*doc, layout, 1, true);
    CHECK_EQ(r1.runs.size(), size_t(1));
    if (!r1.runs.empty()) {
        CHECK(r1.runs[0].tone == TextTone::Comment);
        CHECK_EQ(r1.runs[0].text, std::string("   b */"));
    }
    const shell::TextRowView r2 = shell::text_row(*doc, layout, 2, true);
    CHECK(r2.runs.size() >= 5);
    if (r2.runs.size() >= 5) {
        CHECK(r2.runs[0].tone == TextTone::Name);
        CHECK_EQ(r2.runs[0].text, std::string(".x"));
        CHECK_EQ(r2.runs[0].col, 0);
    }
    // The same row with highlighting off is one plain run.
    const shell::TextRowView off = shell::text_row(*doc, layout, 2, false);
    CHECK_EQ(off.runs.size(), size_t(1));
    if (!off.runs.empty()) CHECK(off.runs[0].tone == TextTone::Plain);
    // Wrapped, a row that starts inside a token still has that token's colour.
    const shell::TextLayout narrow = shell::text_layout(*doc, 8);
    bool comment_rows = true;
    for (size_t i = 0; i < narrow.rows.size() && narrow.rows[i].line < 2; ++i)
        for (const shell::TextRun& run : shell::text_row(*doc, narrow, i, true).runs) comment_rows = comment_rows && run.tone == TextTone::Comment;
    CHECK(comment_rows);
}

CM_TEST(shell_text, control_characters_show_as_dots) {
    const auto doc = plain(std::string("a\x01" "b\x7F"));
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    CHECK_EQ(row_text(shell::text_row(*doc, layout, 0, false)), std::string("a\xC2\xB7" "b\xC2\xB7"));
}

CM_TEST(shell_text, a_heading_line_is_flagged_and_its_mark_never_shown) {
    const std::string text = std::string("intro\n") + shell::kTextHeadingMark + "Record 7\nbody one\n" + shell::kTextHeadingMark +
                             "Record 8\nbody two";
    const auto doc = plain(text);
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    CHECK_EQ(layout.rows.size(), size_t(5));
    CHECK_FALSE(layout.rows[0].heading);
    CHECK(layout.rows[1].heading);
    CHECK(layout.rows[3].heading);
    const shell::TextRowView h = shell::text_row(*doc, layout, 1, true);
    CHECK(h.heading);
    CHECK_EQ(row_text(h), std::string("Record 7"));
    CHECK_EQ(h.number, std::string());
    // Copied, the marks are gone too.
    CHECK_EQ(shell::text_plain(*doc), std::string("intro\nRecord 7\nbody one\nRecord 8\nbody two"));
    CHECK_EQ(shell::text_selection(*doc, layout, 0, 0, 2, 4), std::string("intro\nRecord 7\nbody"));
}

CM_TEST(shell_text, line_numbers_can_be_left_out) {
    shell::TextOptions o;
    o.detect = false;
    o.line_numbers = false;
    const auto doc = shell::TextDocument::build(std::string_view("a\nb"), o);
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    CHECK_EQ(shell::text_row(*doc, layout, 1, false).number, std::string());
}

// --------------------------------------------------------------- selection --

CM_TEST(shell_text, a_selection_copies_the_text_between_its_ends_in_either_order) {
    const auto doc = plain("hello world\nsecond line\nthird");
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    CHECK_EQ(shell::text_selection(*doc, layout, 0, 6, 0, 11), std::string("world"));
    CHECK_EQ(shell::text_selection(*doc, layout, 0, 11, 0, 6), std::string("world"));
    CHECK_EQ(shell::text_selection(*doc, layout, 0, 6, 1, 6), std::string("world\nsecond"));
    CHECK_EQ(shell::text_selection(*doc, layout, 2, 2, 0, 6), std::string("world\nsecond line\nth"));
    CHECK_EQ(shell::text_selection(*doc, layout, 1, 3, 1, 3), std::string());
    // Past the end of a row is the row's end; past the last row is the text's end.
    CHECK_EQ(shell::text_selection(*doc, layout, 2, 0, 2, 500), std::string("third"));
    CHECK_EQ(shell::text_selection(*doc, layout, 2, 0, 99, 0), std::string("third"));
}

CM_TEST(shell_text, rows_of_one_wrapped_line_copy_without_a_line_break) {
    const auto doc = plain("the quick brown fox jumps");
    const shell::TextLayout layout = shell::text_layout(*doc, 12);
    CHECK_EQ(shell::text_selection(*doc, layout, 0, 4, 2, 5), std::string("quick brown fox jumps"));
}

CM_TEST(shell_text, columns_map_through_tabs_and_wide_characters) {
    const auto doc = plain("a\tb\n\xE4\xB8\xAD" "x");
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    // The tab reaches from column 1 to 4: its first half is its start, its second its end.
    CHECK_EQ(shell::text_offset(*doc, layout, 0, 0), uint32_t(0));
    CHECK_EQ(shell::text_offset(*doc, layout, 0, 1), uint32_t(1));
    CHECK_EQ(shell::text_offset(*doc, layout, 0, 2), uint32_t(1));
    CHECK_EQ(shell::text_offset(*doc, layout, 0, 3), uint32_t(2));
    CHECK_EQ(shell::text_offset(*doc, layout, 0, 4), uint32_t(2));
    CHECK_EQ(shell::text_offset(*doc, layout, 0, 5), uint32_t(3));
    // The wide character takes columns 0 and 1: column 1 is its far edge.
    const uint32_t line2 = doc->line_start(1);
    CHECK_EQ(shell::text_offset(*doc, layout, 1, 0), line2);
    CHECK_EQ(shell::text_offset(*doc, layout, 1, 1), line2 + 3);
    CHECK_EQ(shell::text_offset(*doc, layout, 1, 2), line2 + 3);
    CHECK_EQ(shell::text_offset(*doc, layout, 1, 3), line2 + 4);
    CHECK_EQ(shell::text_selection(*doc, layout, 0, 0, 0, 4), std::string("a\t"));
}

CM_TEST(shell_text, word_at_a_column) {
    const auto doc = plain("margin-top: 8px;  x");
    const shell::TextLayout layout = shell::text_layout(*doc, 0);
    using Range = std::pair<int, int>;
    CHECK(shell::text_word_at(*doc, layout, 0, 3) == (Range{0, 10}));
    CHECK(shell::text_word_at(*doc, layout, 0, 0) == (Range{0, 10}));
    CHECK(shell::text_word_at(*doc, layout, 0, 9) == (Range{0, 10}));
    CHECK(shell::text_word_at(*doc, layout, 0, 12) == (Range{12, 15}));
    CHECK(shell::text_word_at(*doc, layout, 0, 18) == (Range{18, 19}));
    // On punctuation or a space: an empty range there. Past the end: at the end.
    CHECK(shell::text_word_at(*doc, layout, 0, 10) == (Range{10, 10}));
    CHECK(shell::text_word_at(*doc, layout, 0, 16) == (Range{16, 16}));
    CHECK(shell::text_word_at(*doc, layout, 0, 40) == (Range{19, 19}));
    CHECK(shell::text_word_at(*doc, layout, 9, 0) == (Range{0, 0}));
}

} // namespace

// A window of columns keeps the runs a view scrolled sideways shows, at their own
// columns, and the row's width.
CM_TEST(shell_text, a_column_window_keeps_only_the_runs_inside_it) {
    const std::string js = "var a = 1; var b = \"x\"; var c = 3;";
    auto doc = shell::TextDocument::build(js);
    const shell::TextLayout lay = shell::text_layout(*doc, 0);
    const shell::TextRowView all = shell::text_row(*doc, lay, 0, true);
    const shell::TextRowView part = shell::text_row(*doc, lay, 0, true, 11, 23);
    CHECK_EQ(part.cols, all.cols);
    std::string seen;
    for (const shell::TextRun& r : part.runs) {
        CHECK(r.col >= 11);
        CHECK(r.col + static_cast<int>(r.text.size()) <= 23);
        seen += r.text;
    }
    CHECK_EQ(seen, std::string("var b = \"x\";"));
    // The runs of the window keep the colours of the whole row.
    bool string_run = false;
    for (const shell::TextRun& r : part.runs) string_run |= r.text == "\"x\"" && r.tone == TextTone::String;
    CHECK(string_run);
    // A wide character across the window's edge is left out.
    auto wide = shell::TextDocument::build(std::string("ab\xE6\xBC\xA2" "cd"));   // a b 漢 c d: 漢 takes columns 2-3
    const shell::TextLayout wl = shell::text_layout(*wide, 0);
    std::string w;
    for (const shell::TextRun& r : shell::text_row(*wide, wl, 0, false, 3, 10).runs) w += r.text;
    CHECK_EQ(w, std::string("cd"));
}

CM_TEST(shell_text, a_failed_regex_lookahead_still_finds_later_regexes) {
    // The class never closes, so the first '/' is a division; "/a/" after it is a
    // regex all the same, as is one after the bracket.
    CHECK_EQ(all_of("x(/[ (/a/ ", TextLang::JavaScript, TextTone::String), std::string("/a/"));
    CHECK_EQ(all_of("x(/[ ] [ (/b/ ", TextLang::JavaScript, TextTone::String), std::string("/b/"));
    CHECK_EQ(all_of("x(/[ ] (/ c/ ", TextLang::JavaScript, TextTone::String), std::string("/[ ] (/"));
    // A '/' inside the class, and an escaped one.
    CHECK_EQ(first_of("a = /[/]x/;", TextLang::JavaScript, TextTone::String), std::string("/[/]x/"));
    CHECK_EQ(first_of("a = /x\\/y/;", TextLang::JavaScript, TextTone::String), std::string("/x\\/y/"));
    // A backslash at a line's end does not carry the regex onto the next line.
    CHECK_EQ(all_of("(/a\\\n/)", TextLang::JavaScript, TextTone::String), std::string());
}

CM_TEST(shell_text, unclosed_regex_classes_scan_in_linear_time) {
    // Each '/' here could open a regex whose class never closes: one fresh scan to
    // the line's end per '/' took minutes on a line this long.
    const auto time_of = [](const std::string& text) {
        const auto t0 = std::chrono::steady_clock::now();
        const auto tokens = shell::text_highlight(text, TextLang::JavaScript);
        CHECK(ascending(tokens, text.size()));
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    };
    std::string a, b = "(/[", c;
    for (int k = 0; k < 200000; ++k) {
        a += "/[";
        b += "\\/";
        c += "(/[x";
    }
    CHECK(time_of(a) < 2.0);
    CHECK(time_of(b) < 2.0);
    CHECK(time_of(c) < 2.0);
}

namespace {
/// The columns a row of ASCII text and tabs takes when drawn from column 0.
int drawn_cols(const shell::TextDocument& doc, const shell::TextRowSpan& r) {
    int col = 0;
    for (uint32_t i = r.start; i < r.end; ++i) col += doc.text()[i] == '\t' ? 4 - col % 4 : 1;
    return col;
}
} // namespace

CM_TEST(shell_text, a_tab_carried_past_a_break_space_is_measured_again) {
    // Broken at the space after "aaaaa": "b\tccc..." starts the next row at column 0,
    // where its tab reaches column 4, not where it reached on the first row.
    auto doc = plain("aaaaa b\tcccccccccccc");
    const shell::TextLayout l = shell::text_layout(*doc, 10);
    CHECK(l.rows.size() >= 2);
    for (const shell::TextRowSpan& r : l.rows) CHECK(drawn_cols(*doc, r) <= 10);
    // Every byte is in exactly one row.
    uint32_t at = l.rows.front().start;
    for (const shell::TextRowSpan& r : l.rows) {
        CHECK_EQ(r.start, at);
        at = r.end;
    }
    CHECK_EQ(at, static_cast<uint32_t>(doc->text().size()));
    // Tabs everywhere, every width.
    for (int cols = 8; cols <= 24; ++cols) {
        auto d = plain("ab cd\tef gh\t\tij kl mn\top qr st\tuv wx yz\t0 12 34\t56 78");
        for (const shell::TextRowSpan& r : shell::text_layout(*d, cols).rows) CHECK(drawn_cols(*d, r) <= cols);
    }
}

CM_TEST(shell_text, zero_width_characters_cannot_make_a_row_unbounded) {
    // "a" and 100,000 combining acute accents: no column ever advances.
    std::string s = "a";
    for (int k = 0; k < 100000; ++k) s += "\xCC\x81";
    auto doc = plain(s);
    for (int wrap : {0, 40}) {
        const shell::TextLayout l = shell::text_layout(*doc, wrap);
        const size_t cap = 4 * static_cast<size_t>(wrap > 0 ? wrap : shell::kTextMaxRowCols);
        CHECK(l.rows.size() > 1);
        uint32_t at = l.rows.front().start;
        for (const shell::TextRowSpan& r : l.rows) {
            CHECK_EQ(r.start, at);
            at = r.end;
            CHECK((r.end - r.start) / 2 <= cap);   // two bytes a character
        }
        CHECK_EQ(at, static_cast<uint32_t>(s.size()));
        // What one row hands the renderer stays as bounded.
        size_t drawn = 0;
        for (const shell::TextRun& run : shell::text_row(*doc, l, 0, false).runs) drawn += run.text.size();
        CHECK(drawn <= 2 * cap + 1);
    }
}

CM_TEST(shell_text, a_selection_kept_as_offsets_lands_on_the_same_text_in_another_layout) {
    auto doc = plain("first line with words\n\tsecond, tabbed and longer than one narrow row\nthird");
    const shell::TextLayout whole = shell::text_layout(*doc, 0);
    const shell::TextLayout narrow = shell::text_layout(*doc, 12);
    CHECK(narrow.rows.size() > whole.rows.size());
    // Every character boundary, both ways.
    for (const shell::TextLayout* from : {&whole, &narrow}) {
        const shell::TextLayout* to = from == &whole ? &narrow : &whole;
        for (size_t r = 0; r < from->rows.size(); ++r) {
            for (int c = 0; c <= 60; ++c) {
                const uint32_t off = shell::text_offset(*doc, *from, r, c);
                const auto [r2, c2] = shell::text_position(*doc, *to, off);
                CHECK_EQ(shell::text_offset(*doc, *to, r2, c2), off);
            }
        }
    }
    // A selection of "second" copies the same text in both layouts.
    const uint32_t a = static_cast<uint32_t>(doc->text().find("second"));
    const uint32_t b = a + 6;
    const auto [ra, ca] = shell::text_position(*doc, narrow, a);
    const auto [rb, cb] = shell::text_position(*doc, narrow, b);
    CHECK_EQ(shell::text_selection(*doc, narrow, ra, ca, rb, cb), std::string("second"));
    const auto [wa, wca] = shell::text_position(*doc, whole, a);
    const auto [wb, wcb] = shell::text_position(*doc, whole, b);
    CHECK_EQ(shell::text_selection(*doc, whole, wa, wca, wb, wcb), std::string("second"));
}

namespace {
std::shared_ptr<const shell::TextDocument> from_bytes(const std::string& s, size_t show_limit = shell::kTextShowLimit) {
    shell::TextOptions o;
    o.detect = false;
    o.show_limit = show_limit;
    return shell::text_document_from_bytes(std::vector<uint8_t>(s.begin(), s.end()), o);
}
} // namespace

CM_TEST(shell_text, bytes_read_as_utf8_with_or_without_a_mark) {
    CHECK_EQ(from_bytes("caf\xC3\xA9")->text(), std::string("caf\xC3\xA9"));
    CHECK_EQ(from_bytes("\xEF\xBB\xBF" "caf\xC3\xA9")->text(), std::string("caf\xC3\xA9"));
    CHECK_EQ(from_bytes("")->text(), std::string());
    CHECK_EQ(from_bytes("\xEF\xBB\xBF")->text(), std::string());
}

CM_TEST(shell_text, a_utf8_mark_keeps_malformed_bytes_utf8) {
    // The mark says UTF-8: a stray byte becomes U+FFFD, and the mark never comes
    // back as three ANSI characters.
    const auto doc = from_bytes("\xEF\xBB\xBF" "caf\xC3\xA9 \xFF end");
    CHECK_EQ(doc->text(), std::string("caf\xC3\xA9 \xEF\xBF\xBD end"));
}

CM_TEST(shell_text, bytes_that_are_not_utf8_read_as_ansi) {
    // 0xE9 alone is not UTF-8: the ANSI code page reads it, ASCII stays as it is.
    const auto doc = from_bytes("caf\xE9 ok");
    CHECK_EQ(doc->text().substr(0, 3), std::string("caf"));
    CHECK(doc->text().find(" ok") != std::string::npos);
    CHECK(doc->text().find("\xEF\xBB\xBF") == std::string::npos);
}

CM_TEST(shell_text, ansi_text_past_the_show_limit_holds_only_what_is_shown) {
    // 3 MB that are not UTF-8, decoded a megabyte at a time: a "\r\n" split between the
    // first two pieces still counts as one line break.
    std::string s(3 * 1024 * 1024 + 7, 'x');
    for (size_t i = 500; i < s.size(); i += 1000) s[i] = '\xE9';
    s[(size_t{1} << 20) - 1] = '\r';
    s[size_t{1} << 20] = '\n';
    const auto doc = from_bytes(s, 1000);
    CHECK_EQ(doc->shown_chars(), size_t(1000));
    CHECK(doc->text().size() <= 4000);
    CHECK(doc->truncated());
    // Every byte is one character in a single-byte code page; then the "\r\n" is one.
    CPINFO cp{};
    if (GetCPInfo(castlemist::core::text_code_page(), &cp) && cp.MaxCharSize == 1) CHECK_EQ(doc->total_chars(), s.size() - 1);
    CHECK(!doc->note().empty());
}

CM_TEST(shell_text, a_selection_end_before_a_zero_width_character_keeps_its_byte) {
    // 15 letters, a space, a combining acute (2 bytes, no column) and X. Wrapped at 16
    // columns the acute starts the second row, so an end at byte 16 is (row 1, col 0).
    // Unwrapped, byte 16 and byte 18 share column 16: a column gives 18 back, so the
    // copy takes the offsets the view saved.
    const std::string s = "abcdefghijklmno \xCC\x81X";
    auto doc = plain(s);
    const shell::TextLayout wrapped = shell::text_layout(*doc, 16);
    const shell::TextLayout whole = shell::text_layout(*doc, 0);
    CHECK_EQ(wrapped.rows.size(), size_t(2));
    CHECK_EQ(wrapped.rows[1].start, uint32_t(16));
    const auto [r, c] = shell::text_position(*doc, whole, 16);
    CHECK_EQ(r, size_t(0));
    CHECK_EQ(c, 16);
    CHECK_EQ(shell::text_offset(*doc, whole, r, c), uint32_t(18));   // the column alone loses the byte
    CHECK_EQ(shell::text_between(*doc, 0, 16), std::string("abcdefghijklmno "));
    CHECK_EQ(shell::text_between(*doc, 16, 0), std::string("abcdefghijklmno "));
    CHECK_EQ(shell::text_between(*doc, 16, 18), std::string("\xCC\x81"));
    CHECK_EQ(shell::text_between(*doc, 17, 1000), std::string("\x81X"));   // clamped to the text
}

CM_TEST(shell_text, a_utf8_piece_never_ends_inside_a_character) {
    // With UTF-8 as the ANSI code page, malformed text is read a piece at a time: a
    // character cut at a piece's end goes whole into the next piece.
    const std::string_view s("ab\xE2\x82\xAC" "cd\xF0\x9F\x98\x80" "e\xC3\xA9", 14);
    CHECK_EQ(shell::utf8_piece_end(s, 2), size_t(2));   // before the euro sign
    CHECK_EQ(shell::utf8_piece_end(s, 3), size_t(2));   // after its lead byte
    CHECK_EQ(shell::utf8_piece_end(s, 4), size_t(2));
    CHECK_EQ(shell::utf8_piece_end(s, 5), size_t(5));   // whole
    for (size_t end = 8; end < 11; ++end) CHECK_EQ(shell::utf8_piece_end(s, end), size_t(7));   // the emoji
    CHECK_EQ(shell::utf8_piece_end(s, 11), size_t(11));
    CHECK_EQ(shell::utf8_piece_end(s, 13), size_t(12));   // e-acute
    CHECK_EQ(shell::utf8_piece_end(s, 14), size_t(14));   // the end of the text
    // Malformed bytes stay where they are: stray continuations, a lone lead at the start.
    const std::string_view bad("\x80\x80\x80\x80\x80x", 6);
    CHECK_EQ(shell::utf8_piece_end(bad, 3), size_t(3));
    CHECK_EQ(shell::utf8_piece_end(std::string_view("\xE2\x82" "x", 3), 2), size_t(2));   // never empty
    CHECK_EQ(shell::utf8_piece_end(std::string_view("a\xC3" "x", 3), 2), size_t(1));
}

// ------------------------------------------------------ each language, closer --

CM_TEST(shell_text, each_kind_of_file_has_its_language_and_its_name) {
    using castlemist::core::TextKind;
    const std::pair<TextKind, const char*> kinds[] = {
        {TextKind::ActionScript, "ActionScript"}, {TextKind::Css, "CSS"}, {TextKind::Documentation, "Documentation"},
        {TextKind::Html, "HTML"}, {TextKind::JavaScript, "JavaScript"}, {TextKind::Json, "JSON"},
        {TextKind::License, "License"}, {TextKind::Php, "PHP"}, {TextKind::Plain, "Plain text"}, {TextKind::Xml, "XML"},
    };
    CHECK_EQ(std::size(kinds), static_cast<size_t>(TextKind::Count));
    for (const auto& [kind, label] : kinds)
        CHECK_EQ(std::string(shell::text_lang_label(shell::text_language(kind))), std::string(label));
    CHECK_EQ(std::string(shell::text_lang_label(TextLang::Plain)), std::string());
}

CM_TEST(shell_text, a_text_with_nothing_to_colour_says_so) {
    const auto none = shell::TextDocument::build(std::string_view("SUCCESS!\n"));
    CHECK(none->lang() == TextLang::Text);
    CHECK_FALSE(none->highlighted());
    CHECK_FALSE(none->too_large_to_highlight());
    CHECK(shell::TextDocument::build(std::string_view("see http://a.com\n"))->highlighted());
}

CM_TEST(shell_text, javascript_template_strings_hold_code) {
    CHECK_EQ(spans("a = `x ${f(1) + `in ${b}`} y`; var c", TextLang::JavaScript),
             std::string("S<`x > M<${> T<f> N<1> S<`in > M<${> M<}> S<`> M<}> S< y`> K<var>"));
    // Braces inside the "${...}" are its own; a '`' or a "${" can follow its end at once.
    CHECK_EQ(spans("`${ {k: 1}.k }${2}\\`${3}`;'z'", TextLang::JavaScript),
             std::string("S<`> M<${> A<k> N<1> M<}> M<${> N<2> M<}> S<\\`> M<${> N<3> M<}> S<`> S<'z'>"));
    // Over lines, and never closed.
    CHECK_EQ(spans("`a\nb", TextLang::JavaScript), std::string("S<`a\nb>"));
    CHECK_EQ(spans("`a${", TextLang::JavaScript), std::string("S<`a> M<${>"));
    CHECK_EQ(spans("`a${b}", TextLang::JavaScript), std::string("S<`a> M<${> M<}>"));
}

CM_TEST(shell_text, javascript_words_that_are_names_are_not_keywords) {
    CHECK_EQ(spans("Y.get('a').delete(b); e.default; x.of", TextLang::JavaScript), std::string("T<get> S<'a'> T<delete>"));
    CHECK_EQ(spans("var from = get(1), of = set;", TextLang::JavaScript), std::string("K<var> T<get> N<1>"));
    CHECK_EQ(spans("import a from 'b'; for (x of y) {}", TextLang::JavaScript),
             std::string("K<import> K<from> S<'b'> K<for> K<of>"));
    CHECK_EQ(spans("[...this.a]", TextLang::JavaScript), std::string("K<this>"));
    // Keys of an object, also when they are keywords or quoted; not "? :", not a switch.
    CHECK_EQ(spans("a({class: 1, 'b': c ? d : 2, default: 3})", TextLang::JavaScript),
             std::string("T<a> A<class> N<1> A<'b'> N<2> A<default> N<3>"));
    CHECK_EQ(spans("switch (a) { default: b }", TextLang::JavaScript), std::string("K<switch> K<default>"));
    // "i++ / 2" divides, and a number's method is not part of it.
    CHECK_EQ(spans("i++ / 2; j / 3", TextLang::JavaScript), std::string("N<2> N<3>"));
    CHECK_EQ(spans("1.5.toFixed(2)", TextLang::JavaScript), std::string("N<1.5> T<toFixed> N<2>"));
}

CM_TEST(shell_text, actionscript_parameters_and_metadata) {
    CHECK_EQ(spans("public function get size(a:int, b:Sprite = null):Number { return x as Sprite; }", TextLang::ActionScript),
             std::string("K<public> K<function> K<get> T<size> K<int> K<null> K<Number> K<return> K<as>"));
    CHECK_EQ(spans("[Embed(source=\"a.png\")]\nvar r:RegExp = /a+/g; /* c */", TextLang::ActionScript),
             std::string("T<Embed> S<\"a.png\"> K<var> S</a+/g> C</* c */>"));
}

CM_TEST(shell_text, php_strings_hold_variables_and_heredocs_end_at_their_name) {
    CHECK_EQ(spans("<?php $a = \"n $b \\$c\"; $d->class; fn($x) => 1;", TextLang::Php),
             std::string("M<<?php> V<$a> S<\"n > V<$b> S< \\$c\"> V<$d> K<fn> V<$x> N<1>"));
    CHECK_EQ(spans("<?php $a = <<<EOT\n $b EOTX\n  EOT;\n$c = 'x';", TextLang::Php),
             std::string("M<<?php> V<$a> S<<<<EOT\n > V<$b> S< EOTX\n  EOT> V<$c> S<'x'>"));
    CHECK_EQ(spans("<?php <<<'EOT'\n $b\nEOT;", TextLang::Php), std::string("M<<?php> S<<<<'EOT'\n $b\nEOT>"));
    CHECK_EQ(spans("<?php $a <<< 2;", TextLang::Php), std::string("M<<?php> V<$a> N<2>"));
}

CM_TEST(shell_text, php_blocks_end_where_php_ends_them) {
    // Not inside a string or a block comment; also inside a line comment.
    CHECK_EQ(spans("<?php echo '?>'; /* ?> */ ?><b>", TextLang::Php),
             std::string("M<<?php> K<echo> S<'?>'> C</* ?> */> M<?>> T<b>"));
    CHECK_EQ(spans("<?php // x ?><b>", TextLang::Php), std::string("M<<?php> C<// x > M<?>> T<b>"));
    CHECK_EQ(spans("<? echo 1 ?><?xml ?>", TextLang::Php), std::string("M<<?> K<echo> N<1> M<?>> M<<?xml ?>>"));
}

CM_TEST(shell_text, php_anywhere_in_a_page_keeps_the_page_around_it) {
    CHECK_EQ(spans("<a href=\"x<?= $u ?>y\" <?php b() ?>>t</a>", TextLang::Php),
             std::string("T<a> A<href> S<\"x> M<<?=> V<$u> M<?>> S<y\"> M<<?php> T<b> M<?>> T<a>"));
    CHECK_EQ(spans("<script>var a = <?php echo '</script>' ?>;</script><i>", TextLang::Php),
             std::string("T<script> K<var> M<<?php> K<echo> S<'</script>'> M<?>> T<script> T<i>"));
    // The same in a page whose kind is HTML (its PHP comes late).
    CHECK_EQ(spans("<p><?php $x ?></p>", TextLang::Html), std::string("T<p> M<<?php> V<$x> M<?>> T<p>"));
}

CM_TEST(shell_text, html_scripts_are_read_by_their_type) {
    CHECK_EQ(spans("<script type=\"application/json\">{\"a\": 1}</script>", TextLang::Html),
             std::string("T<script> A<type> S<\"application/json\"> A<\"a\"> N<1> T<script>"));
    CHECK_EQ(spans("<script type='text/x-template'><b c=d>var</b></script>", TextLang::Html),
             std::string("T<script> A<type> S<'text/x-template'> T<b> A<c> S<d> T<b> T<script>"));
    CHECK_EQ(spans("<script type=module>var a</script>", TextLang::Html),
             std::string("T<script> A<type> S<module> K<var> T<script>"));
    // A quote that never closes ends with its tag.
    CHECK_EQ(spans("<a b=\"c>d</a>", TextLang::Html), std::string("T<a> A<b> S<\"c> T<a>"));
}

CM_TEST(shell_text, css_at_rules_nested_rules_and_attribute_selectors) {
    CHECK_EQ(spans("@media screen and (max-width: 60em){a{b:c}}", TextLang::Css),
             std::string("K<@media> K<and> A<max-width> N<60em> T<a> A<b>"));
    CHECK_EQ(spans("@import url(a.css);\n@font-face{src:url('b')}", TextLang::Css),
             std::string("K<@import> T<url> S<a.css> K<@font-face> A<src> T<url> S<'b'>"));
    CHECK_EQ(spans("a{color:red;&:hover{top:1px}left:2px}", TextLang::Css),
             std::string("T<a> A<color> T<hover> A<top> N<1px> A<left> N<2px>"));
    CHECK_EQ(spans("input[type=text],a[b=\"c\"]{--x:1}", TextLang::Css),
             std::string("T<input> A<type> S<text> T<a> A<b> S<\"c\"> A<--x> N<1>"));
}

CM_TEST(shell_text, json_strings_may_hold_line_ends_and_bare_quotes) {
    // As in the archive's largest text (base 700).
    CHECK_EQ(spans("{\"d\":\"Use the `\"app\"` one:\n\n  \"a\": b(\"c\", 1); // x\",\"n\":[\"e\",\"f\"],\"t\":true}", TextLang::Json),
             std::string("A<\"d\"> S<\"Use the `\"app\"` one:\n\n  \"a\": b(\"c\", 1); // x\"> A<\"n\"> S<\"e\"> S<\"f\"> A<\"t\"> K<true>"));
    CHECK_EQ(spans("{\"a\": \"x\", // c\n \"b\": 1} /* d */", TextLang::Json),
             std::string("A<\"a\"> S<\"x\"> C<// c> A<\"b\"> N<1> C</* d */>"));
    CHECK_EQ(spans("{\"a\":\"b\"}\n{\"a\":\"c\"}", TextLang::Json), std::string("A<\"a\"> S<\"b\"> A<\"a\"> S<\"c\">"));
    // A quote left out: the keys after it are keys again.
    CHECK_EQ(spans("{\"a\": \"open,\n \"b\": \"x\",\n \"c\": 2}", TextLang::Json),
             std::string("A<\"a\"> S<\"open,\n \"b\": \"x\"> A<\"c\"> N<2>"));
}

CM_TEST(shell_text, one_loose_piece_does_not_colour_what_follows_it) {
    // JSON as people write it: bare keys, NaN, one value per line.
    CHECK_EQ(spans("{a:\"x\", b:\"y\", c: 1}\n{\"k\": \"v\"}", TextLang::Json),
             std::string("S<\"x\"> S<\"y\"> N<1> A<\"k\"> S<\"v\">"));
    CHECK_EQ(spans("[\"a\", Infinity, \"b\", NaN, \"c\"]", TextLang::Json), std::string("S<\"a\"> S<\"b\"> S<\"c\">"));
    CHECK_EQ(spans("\"a\"\n\"b\"", TextLang::Json), std::string("S<\"a\"> S<\"b\">"));
    // XML elements that only share a name with HTML's; an SVG's style is still CSS.
    CHECK_EQ(spans("<style><font size='3'/></style><script> <step id='1'/></script>", TextLang::Xml),
             std::string("T<style> T<font> A<size> S<'3'> T<style> T<script> T<step> A<id> S<'1'> T<script>"));
    CHECK_EQ(spans("<style>a{b:c}</style>", TextLang::Xml), std::string("T<style> T<a> A<b> T<style>"));
    // A brace in a string or a comment opens no rule.
    CHECK_EQ(spans(".a{content:'{';color:red}", TextLang::Css), std::string("T<.a> A<content> S<'{'> A<color>"));
    CHECK_EQ(spans("a{b/*{*/:c}", TextLang::Css), std::string("T<a> A<b> C</*{*/>"));
    // A PHP file that is only markup.
    CHECK_EQ(spans("<b class=\"x\">it's</b>", TextLang::Php), std::string("T<b> A<class> S<\"x\"> T<b>"));
    CHECK_EQ(spans("www.9 www.a.com", TextLang::Text), std::string("L<www.a.com>"));
}

CM_TEST(shell_text, documents_colour_headings_lists_code_and_links_only) {
    CHECK_EQ(spans("App Change History\n==================\n\n3.11.0\n------\n\n* Fix `show()` in 3 views, see https://a.com/b.\n"
                   "  function return var 12\n\n### Model\n\n1. [text](http://c.d) [Ticket #25] `open\n",
                   TextLang::Documentation),
             std::string("H<App Change History> H<==================> H<3.11.0> H<------> K<*> S<`show()`> L<https://a.com/b> "
                         "H<### Model> K<1.> T<text> L<http://c.d>"));
    // Code: fenced, over lines, and indented after an empty line, but not in a list.
    CHECK_EQ(spans("a\n\n    code 1\n    code 2\nb\n```js\n# x\n```\nc", TextLang::Documentation),
             std::string("S<code 1> S<code 2> S<```js> S<# x> S<```>"));
    CHECK_EQ(spans("* a\n\n      more of a\n", TextLang::Documentation), std::string("K<*>"));
    // A rule under nothing, and "#1", are no headings.
    CHECK_EQ(spans("\n-----\n\n#1 is a ticket\n", TextLang::Documentation), std::string());
}

CM_TEST(shell_text, licences_colour_titles_and_links_only) {
    CHECK_EQ(spans("\n        Apache License\n   http://www.apache.org/licenses/\n\n   TERMS AND CONDITIONS\n\n   1. Definitions.\n\n"
                   "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT\nWARRANTY OF ANY KIND.\n\n"
                   "  * Neither the `name` of\n    the function new 12\n\nICU\n---\n\nlast line of a paragraph\nends here\n------\n",
                   TextLang::License),
             std::string("L<http://www.apache.org/licenses/> H<TERMS AND CONDITIONS> H<1. Definitions.> H<ICU> H<--->"));
}

CM_TEST(shell_text, a_view_in_the_middle_of_a_long_span_has_its_colour) {
    // A comment and a template string over thousands of lines, seen from inside.
    std::string js = "var a = 1; /* start\n";
    for (int k = 0; k < 5000; ++k) js += "var not_code = 'x';\n";
    js += "end */ var b = `t\n";
    for (int k = 0; k < 5000; ++k) js += "return 1;\n";
    js += "`; var c = 2;";
    shell::TextOptions o;
    o.detect = false;
    o.lang = TextLang::JavaScript;
    const auto doc = shell::TextDocument::build(std::string_view(js), o);
    const shell::TextLayout l = shell::text_layout(*doc, 0);
    const auto only = [&](size_t row, TextTone tone) {
        const auto v = shell::text_row(*doc, l, row, true);
        return v.runs.size() == 1 && v.runs[0].tone == tone;
    };
    CHECK(only(2500, TextTone::Comment));
    CHECK(only(7500, TextTone::String));
    CHECK(shell::text_row(*doc, l, l.rows.size() - 1, true).runs.size() > 3);
}

CM_TEST(shell_text, colours_change_neither_the_numbers_nor_what_is_copied) {
    const std::string md = "Title\n=====\n\n* `a` http://b.c\n";
    const auto doc = shell::TextDocument::build(std::string_view(md));
    CHECK(doc->lang() == TextLang::Documentation);
    const shell::TextLayout l = shell::text_layout(*doc, 0);
    for (size_t i = 0; i < l.rows.size(); ++i) {
        const auto on = shell::text_row(*doc, l, i, true), off = shell::text_row(*doc, l, i, false);
        CHECK_EQ(row_text(on), row_text(off));
        CHECK_EQ(on.number, off.number);
        CHECK_EQ(on.cols, off.cols);
    }
    CHECK_EQ(shell::text_selection(*doc, l, 0, 0, 3, 5), std::string("Title\n=====\n\n* `a`"));
}

namespace {
constexpr TextLang kColoured[] = {TextLang::Css,          TextLang::Html, TextLang::Xml,           TextLang::JavaScript, TextLang::Json,
                                  TextLang::ActionScript, TextLang::Php,  TextLang::Documentation, TextLang::License,    TextLang::Text};
} // namespace

CM_TEST(shell_text, scanners_survive_any_mix_of_their_pieces) {
    // Pieces that open, close and break off things, in 20,000 fixed random orders, each
    // read as every language: spans in order, inside the text, never empty.
    const std::string_view pieces[] = {
        "<", ">", "</", "/>", "<a ", "b=", "'", "\"", "`", "${", "}", "{", "(", ")", "[", "]", "/", "*/", "/*", "//", "\\", "\n", " ",
        "<?php ", "?>", "<?=", "<<<A\n", "\nA", "$x", "<script>", "</script>", "<style>", "</style>", "<script type=x>", "<!--", "-->",
        "<![CDATA[", "]]>", "&amp;", "@media ", ":", ";", ",", "#", "-", "=", "---", "===", "```", "* ", "1.", "0x", "e+", "http://a", "\xC3\xA9",
        "\xFF", "url(", "!", "get", "return", "class", "true", "    ", "+", "++", ".", "...", "<?", "|", "\t"};
    uint32_t seed = 12345;
    const auto next = [&](uint32_t n) {
        seed = seed * 1664525 + 1013904223;
        return (seed >> 8) % n;
    };
    size_t bad = 0;
    for (int round = 0; round < 20000; ++round) {
        std::string s;
        for (uint32_t k = 1 + next(24); k > 0; --k) s += pieces[next(static_cast<uint32_t>(std::size(pieces)))];
        for (TextLang lang : kColoured) bad += !ascending(shell::text_highlight(s, lang), s.size());
    }
    CHECK_EQ(bad, size_t(0));
}

CM_TEST(shell_text, every_scanner_stays_linear_on_repeated_openings) {
    // Each piece opens something that never closes, 200,000 times on end: a scanner that
    // looks to the end of the text from each would take minutes.
    const std::string_view pieces[] = {
        "<", "<a", "<a ", "<a b='", "<a b=\"c", "<!", "<!-", "<?", "<?php ", "<?=", "<?php ?>", "<script>", "<script type=x>", "<style>", "&", "&a", "'",
        "\"", "\"a\",", "\"a", "`", "`${", "${", "{", "}", "(", "[", "[a](", "](", "/", "/[", "/*", "\\", "a:", "a{", "{a:", "a ", "a", "@a ",
        "url(", "#", "# ", "* ", "\n", "\n\n", "a\n---\n", "``` ", "``", "`\n", "<<<A\n", "<<<A", "$", "\"$a", "http://", "www.a", "((", "http://a(", "-", "0x",
        "1e+", ". ", " \"", ",\"", "\" ,\""};
    double worst = 0;
    std::string slowest;
    for (const std::string_view piece : pieces) {
        std::string s;
        for (int k = 0; k < 200000; ++k) s += piece;
        for (TextLang lang : kColoured) {
            const auto t0 = std::chrono::steady_clock::now();
            const auto tokens = shell::text_highlight(s, lang);
            const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            CHECK(ascending(tokens, s.size()));
            if (took > worst) {
                worst = took;
                slowest = std::string(shell::text_lang_label(lang)) + " on " + std::string(piece);
            }
        }
    }
    std::printf("    slowest: %.0f ms, %s\n", worst * 1000, slowest.c_str());
    CHECK(worst < 2.0);
}
