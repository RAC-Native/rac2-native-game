// What Corrected Texts takes from the player's own discs, by number: rac2-corrected-texts-check <American disc> <European disc>.
// Prints no text: only the numbers, the lengths, and how much of a text's words the two discs share, by which a text taken from
// another's place shows (0 of many words).
#include <runtime/kernel/corrected_texts.h>
#include <runtime/kernel/languages.h>

#include <formats/iso9660.h>

#include <cctype>
#include <cstdio>
#include <set>

namespace {
std::set<std::string> words(const std::string& s) {
    std::set<std::string> out;
    std::string w;
    for (const char c : s + " ") {
        const auto ch = static_cast<unsigned char>(c);
        if (std::isalnum(ch) != 0 || ch >= 0x80) {
            w.push_back(static_cast<char>(std::tolower(ch)));
        } else if (!w.empty()) {
            out.insert(w);
            w.clear();
        }
    }
    return out;
}
}  // namespace

int main(int argc, char** argv) {
    rac2::formats::Iso us_disc, pal_disc;
    if (argc != 3 || !us_disc.open(argv[1]) || !pal_disc.open(argv[2])) {
        std::fprintf(stderr, "usage: rac2-corrected-texts-check <American disc's image> <European disc's image>\n");
        return 2;
    }
    const auto us = rac2::disc_texts(us_disc), pal = rac2::disc_texts(pal_disc);
    if (us.empty() || pal.empty()) {
        std::fprintf(stderr, "the texts were not found on the %s disc\n", us.empty() ? "American" : "European");
        return 1;
    }
    for (const int lang : {rac2::kLangEn, rac2::kLangFr, rac2::kLangDe, rac2::kLangEs, rac2::kLangIt}) {
        const auto l = static_cast<size_t>(lang);
        const rac2::TextTable c = rac2::corrections(lang, us[l], pal[l]);
        size_t bytes = 0, same = 0;
        for (const auto& [id, s] : c) {
            bytes += s.size() + 1;
            const std::string& was = us[l].at(id);
            if (was == s) {
                ++same;
                continue;
            }
            const auto a = words(was), b = words(s);
            size_t shared = 0;
            for (const auto& w : b) shared += a.count(w);
            std::printf("%s %5d -> %5d  %4zu -> %4zu bytes  %3zu of %3zu words%s\n", rac2::language_code(lang), id, rac2::european_text(id), was.size(), s.size(),
                        shared, b.size(), shared == 0 ? "  <- none shared" : "");
        }
        std::printf("%s: %zu of %zu texts taken, %zu of them already the same, %zu bytes\n", rac2::language_code(lang), c.size(), us[l].size(), same, bytes);
    }
    return 0;
}
