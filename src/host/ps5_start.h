#pragma once
// host/ps5_start.h: a program started on the PS5 as a payload (docs/ps5.md). The console's ELF loader gives it neither arguments
// nor an environment, so they come from a file, <the settings' folder>/boot.args (/data/rac2-native/boot.args): a line each,
// NAME=value for a variable, anything else an argument; '#' starts a comment. The program runs on a thread with a stack as
// large as the other systems' main thread has. Host code.
#if defined(__PROSPERO__)
#include <platform/platform.h>

#include <pthread.h>

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

namespace rac2::ps5 {

using Program = int (*)(int, char**);

struct Start {
    Program program = nullptr;
    std::vector<std::string> args;
    int result = 1;
};

inline bool is_variable(const std::string& line) {
    const std::size_t eq = line.find('=');
    if (eq == std::string::npos || eq == 0) return false;
    for (std::size_t i = 0; i < eq; ++i) {
        const char c = line[i];
        if (!((c >= 'A' && c <= 'Z') || (i > 0 && c >= '0' && c <= '9') || c == '_')) return false;
    }
    return true;
}

inline void* run(void* p) {
    auto& s = *static_cast<Start*>(p);
    std::vector<char*> argv;
    for (std::string& a : s.args) argv.push_back(a.data());
    argv.push_back(nullptr);
    s.result = s.program(static_cast<int>(s.args.size()), argv.data());
    return nullptr;
}

inline int start(Program program, const char* name, int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::setvbuf(stderr, nullptr, _IOLBF, 0);
    Start s;
    s.program = program;
    s.args.emplace_back(name);
    if (argc > 1) {  // (a loader that gives arguments: theirs)
        s.args.insert(s.args.end(), argv + 1, argv + argc);
    } else {
        const auto file = rac::platform::config_dir() / "boot.args";
        std::ifstream in(file);
        if (!in) std::fprintf(stderr, "%s: no %s\n", name, file.c_str());
        for (std::string line; std::getline(in, line);) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
            if (line.empty() || line[0] == '#') continue;
            if (is_variable(line)) rac::platform::set_environment(line.substr(0, line.find('=')).c_str(), line.substr(line.find('=') + 1));
            else s.args.push_back(line);
        }
    }
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_t t{};
    int err = -1;
    for (std::size_t mb = 64; mb >= 8 && err != 0; mb /= 2)
        if (pthread_attr_setstacksize(&attr, mb << 20) == 0) err = pthread_create(&t, &attr, run, &s);
    pthread_attr_destroy(&attr);
    if (err != 0) {
        std::fprintf(stderr, "%s: no thread to run on (error %d)\n", name, err);
        return 1;
    }
    pthread_join(t, nullptr);
    std::fprintf(stderr, "%s: ended with %d\n", name, s.result);
    return s.result;
}

}  // namespace rac2::ps5
#endif
