#include <runtime/recomp/rc_recovered.h>
#include <cstdio>
#include <fstream>

namespace rac2::rc {

void Placements::load(const std::filesystem::path& path) {
    place = {};
    std::ifstream in(path);
    std::string tag;
    decltype(place) next{};
    if (!(in >> tag) || tag != "recovered-v1") return;
    for (auto& slot : next)
        if (!(in >> slot) || slot > 8) return;
    if ((in >> std::ws).eof()) place = next;
}

void Placements::store(const std::filesystem::path& path) const {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (place == decltype(place){}) {
        fs::remove(path, ec);
    } else {
        auto part = path;
        part += ".part";
        std::ofstream out(part, std::ios::trunc);
        out << "recovered-v1";
        for (auto slot : place) out << ' ' << slot;
        out << '\n';
        out.close();
        if (out) fs::rename(part, path, ec);
        else ec = std::make_error_code(std::errc::io_error);
    }
    if (ec) std::fprintf(stderr, "[rings] %s: %s\n", path.string().c_str(), ec.message().c_str());
}

}  // namespace rac2::rc
