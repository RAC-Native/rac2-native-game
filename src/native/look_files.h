// Whether a folder has lights or materials for a level (docs/materials.md): levelNN.txt or classes.txt with a line in it.
#pragma once

#include <cctype>
#include <filesystem>
#include <fstream>
#include <string>

namespace rac2::native {

inline bool look_file_name(const std::string& n) {
    const auto digit = [&](size_t i) { return std::isdigit(static_cast<unsigned char>(n[i])) != 0; };
    return n == "classes.txt" || (n.size() == 11 && n.starts_with("level") && n.ends_with(".txt") && digit(5) && digit(6));
}

// A file of comments and empty lines marks nothing.
inline bool look_files_in(const std::filesystem::path& dir) {
    std::error_code ec;
    for (std::filesystem::directory_iterator i(dir, ec), end; !ec && i != end; i.increment(ec)) {
        if (!look_file_name(i->path().filename().string())) continue;
        std::ifstream f(i->path());
        for (std::string line; std::getline(f, line);) {
            const auto at = line.find_first_not_of(" \t\r");
            if (at != std::string::npos && line[at] != '#') return true;
        }
    }
    return false;
}

}  // namespace rac2::native
