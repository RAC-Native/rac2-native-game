// Corrected Texts' parts (runtime/kernel/corrected_texts.h) on made-up texts: no game data.
#include <runtime/kernel/corrected_texts.h>
#include <runtime/kernel/languages.h>

#include <cstdio>
#include <cstring>
#include <set>

using namespace rac2;

namespace {
int failed = 0;
void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL %s\n", what);
        ++failed;
    }
}
void put(std::vector<uint8_t>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
}
// a block of eight tables, one of them `texts` for the language `lang`, after `before` bytes of something else
std::vector<uint8_t> block(size_t before, uint32_t lang, const TextTable& texts) {
    std::vector<uint8_t> b(before, 0xee), strings;
    for (uint32_t l = 0; l < 8; ++l) put(b, l == lang ? 0x20 : 0);
    put(b, static_cast<uint32_t>(texts.size()));
    put(b, 0);
    for (const auto& [id, s] : texts) {
        put(b, static_cast<uint32_t>(8 + 16 * texts.size() + strings.size()));
        put(b, static_cast<uint32_t>(id));
        put(b, ~0u);
        put(b, 0);
        strings.insert(strings.end(), s.begin(), s.end());
        strings.push_back(0);
    }
    b.insert(b.end(), strings.begin(), strings.end());
    return b;
}
}  // namespace

int main() {
    const TextTable some = {{2475, "uno"}, {12510, ""}, {7054, "due\x01tre"}};
    std::vector<uint8_t> b = block(100, kLangIt, some);
    const auto read = text_tables(b, 100);
    check(read.size() == 8 && read[kLangIt] == some && read[kLangEn].empty(), "a block is read");
    check(text_tables(b, b.size() - 8).empty(), "a block past the end");
    std::vector<uint8_t> cut(b.begin(), b.end() - 1);
    check(text_tables(cut, 100).empty(), "a string without its end");
    std::vector<uint8_t> many = b;
    many[100 + 0x20 + 3] = 0x7f;  // (the count)
    check(text_tables(many, 100).empty(), "a count past the end");

    // the numbers: a text alone before the run it is in, no two American texts with one European number
    check(european_text(2475) == 2475 && european_text(7054) == 7058 && european_text(11622) == 7132 && european_text(11623) == 2936, "the numbers");
    check(european_text(1) == -1 && european_text(20000) == -1, "a number not known");
    std::set<int32_t> seen;
    int doubled = 0;
    for (int32_t id = 0; id < 20000; ++id)
        if (const int32_t e = european_text(id); e >= 0 && !seen.insert(e).second) ++doubled;
    check(doubled == 0, "two American texts with one European number");

    // every text taken has a European number: all the ids there, each its own string
    TextTable us, pal;
    for (int32_t id = 0; id < 20000; ++id) {
        us[id] = "us " + std::to_string(id) + (id == 11753 ? " needs 350 KB" : "");
        pal[id] = "pal " + std::to_string(id);
    }
    size_t all = 0;
    for (const int lang : {kLangEn, kLangFr, kLangDe, kLangEs, kLangIt}) {
        const TextTable c = corrections(lang, us, pal);
        check(!c.empty(), "a language without corrections");
        for (const auto& [id, s] : c)
            check(id == 11753 ? s == "us 11753 needs 475 KB" : s == "pal " + std::to_string(european_text(id)), "a correction is another text's");
        all += c.size();
    }
    check(corrections(kLangEn, us, pal).size() == 7, "English takes seven");
    check(corrections(kLangEs, us, pal).count(12510) == 1 && corrections(kLangDe, us, pal).count(12510) == 0, "a language's own");
    check(corrections(kLangIt, us, pal).count(11753) == 0 && corrections(kLangFr, us, pal).count(11753) == 1, "the card's messages: French only");
    check(corrections(kLangFr, us, {}).size() == 1 && corrections(kLangIt, {}, pal).empty(), "a text one disc lacks");
    check(corrections(kLangJa, us, pal).empty(), "no Japanese");
    check(!corrected_texts_available() && corrected_text(2475) == 0, "without the discs nothing is answered");
    if (!failed) std::printf("Corrected texts tests passed (%zu texts in five languages)\n", all);
    return failed != 0;
}
