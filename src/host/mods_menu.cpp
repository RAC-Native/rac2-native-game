// The title menu's Options > Mods (mods_menu.h).
#include "host/mods_menu.h"

#include <runtime/kernel/mods.h>

#include <rac/mods/library.h>
#include <rac/mods/menu.h>

#include <string>
#include <string_view>
#include <vector>

namespace rac2::host {

namespace {
using rac::mods::Lang;
using rac::mods::Word;

// The engine's warning before a mod's code is turned on, in the space this menu has for a row's help (three lines, two in the HD menus)
const char* confirm_help(Lang lang) {
    constexpr const char* words[] = {
        "This mod runs a program of its own on your computer, with your rights. Cross again only if you trust its source.",
        "Ce mod exécute son propre programme sur ton ordinateur, avec tes droits. Croix encore si tu fais confiance à sa source.",
        "Diese Mod führt ein eigenes Programm mit deinen Rechten aus. Noch einmal Kreuz nur, wenn du ihrer Herkunft vertraust.",
        "Este mod ejecuta su propio programa en tu ordenador, con tus permisos. Cruz otra vez solo si confías en su origen.",
        "Questa mod esegue un suo programma sul tuo computer, con i tuoi permessi. Croce di nuovo solo se ti fidi della provenienza."};
    return words[static_cast<int>(lang)];
}

// A mod's own words, for the game's font: Latin-1 only, whose cell of the ampersand holds a pad's button
std::string safe(std::string_view s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto ch = static_cast<unsigned char>(s[i]);
        if (ch < 0x80) {
            out += ch < 0x20 || ch == 0x7f ? ' ' : ch == '&' ? '+' : static_cast<char>(ch);
            continue;
        }
        std::size_t n = 1;
        while (i + n < s.size() && (static_cast<unsigned char>(s[i + n]) & 0xc0) == 0x80) ++n;
        if ((ch == 0xc2 || ch == 0xc3) && n == 2) out += s.substr(i, n);
        else out += '?';
        i += n - 1;
    }
    return out;
}

// No more than the menu can show: cut after a word
std::string shorter(std::string s) {
    constexpr std::size_t kMost = 130;
    if (s.size() <= kMost) return s;
    const std::size_t space = s.rfind(' ', kMost);
    std::size_t end = space != std::string::npos && space > 0 ? space : kMost;
    while (end > 0 && (static_cast<unsigned char>(s[end]) & 0xc0) == 0x80) --end;  // (not inside a letter)
    return s.substr(0, end) + "...";
}

struct Page {
    explicit Page(rac::mods::Library& l) : library(l), source(l), menu(source, 1, safe) {}
    rac::mods::Library& library;
    rac::mods::LibrarySource source;
    rac::mods::Menu menu;
    rc::MenuPage page{};
};
Page& self(void* user) { return *static_cast<Page*>(user); }
}  // namespace

const rc::MenuPage* mods_menu_page(rac::mods::Library& library) {
    static Page p(library);
    rc::MenuPage& page = p.page;
    page.entry = "Mods";
    page.help = "";
    page.rows = 0;
    page.user = &p;
    page.count = [](void* user) { return self(user).source.count(); };
    page.row = [](void* user, int i, std::string& name, std::string& value) {
        name = self(user).menu.name(i);
        value = self(user).menu.value(i, Lang::kEn);
    };
    page.step = [](void* user, int i, int) { self(user).menu.step(i); };  // (two values: any press, the other)
    page.opened = page.moved = [](void* user) { self(user).menu.drop_confirm(); };
    page.section = [](const rc::MenuPage& of, rc::Section, int language, std::vector<rc::PauseRow>& out) {
        const rac::mods::Menu& menu = self(of.user).menu;
        const Lang lang = static_cast<Lang>(language);  // (the same order: English, French, German, Spanish, Italian)
        for (int i = 0; i < self(of.user).source.count(); ++i) {
            const bool confirm = menu.row_state(i) == rac::mods::RowState::kConfirm;
            out.push_back({&of, i, menu.name(i), menu.value(i, lang), confirm ? confirm_help(lang) : shorter(menu.help(i, lang))});
        }
    };
    page.text = [](void* user, rc::MenuPage::Text what, int language) -> std::string {
        const Lang lang = static_cast<Lang>(language);
        switch (what) {
        case rc::MenuPage::Text::Entry: return rac::mods::word(Word::kTitle, lang);
        case rc::MenuPage::Text::Help: return rac::mods::word(Word::kOptionsHelp, lang);
        case rc::MenuPage::Text::Note: break;
        }
        return rac::mods::notice(self(user).library.active_count(), lang);
    };
    return &page;
}

void mods_menu_attach() {
    rac::mods::Library& library = mods_library();
    if (!library.list().empty()) rc::menu_set_title_page(mods_menu_page(library));
}

}  // namespace rac2::host
