// The GPU the game draws on (Options > Display > GPU, RAC2_GPU): the machine's devices as the renderer saw them, the
// player's choice, and the names the row shows. rac1-native's GPU row (its src/platform/gpu_select.h), on RAC2's host.
//
// The choice is kept by name and UUID (VkPhysicalDeviceIDProperties::deviceUUID: it stays when an eGPU comes back at
// another bus address, and tells two identical cards apart): the UUID is matched first, then the name. It is read at the
// renderer's start only (a device cannot change under a running renderer): a change applies from the next start.
#pragma once

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace rac2::render {

struct GpuDevice {
    std::string name;  // the driver's full name ("AMD Radeon 890M Graphics (RADV GFX1150)")
    std::string uuid;  // "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx"
    const char* type = "other";  // "discrete", "integrated", "virtual", "cpu", "other"
    bool usable = false;  // Vulkan 1.3, the swapchain, a queue that draws and shows the window: the renderer can run on it
};

// (before create_renderer) the player's choice, from the settings (both empty: Automatic). RAC2_GPU, when set, wins.
void set_gpu_choice(const std::string& name, const std::string& uuid);
// (after create_renderer) every Vulkan device the renderer saw, in the driver's order; empty for Metal or before the start
const std::vector<GpuDevice>& gpu_devices();
// (after create_renderer) the one it runs on (an index of gpu_devices(); -1 none)
int gpu_running();
// (the Vulkan renderer's side: the choice read, the devices and the running one recorded)
void gpu_choice(std::string& name, std::string& uuid);
void gpu_set_devices(std::vector<GpuDevice> devices, int running);

// a device's UUID as text
inline std::string gpu_uuid_text(const std::uint8_t* u) {
    char b[40];
    std::snprintf(b, sizeof b, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", u[0], u[1], u[2], u[3], u[4], u[5], u[6],
                  u[7], u[8], u[9], u[10], u[11], u[12], u[13], u[14], u[15]);
    return b;
}

// `hay` holds `needle`, any case
inline bool gpu_contains(const std::string& hay, const std::string& needle) {
    auto low = [](std::string x) {
        for (char& c : x) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return x;
    };
    return low(hay).find(low(needle)) != std::string::npos;
}

// A device's name for the row, by general rules (no table of models; rac1-native's gpu_short_name): what is in parentheses
// or brackets dropped ("(RADV GFX1150)", "(R)", "(LLVM 19.1.7, 256 bits)") -- unless the group starts with a vendor word, as a
// layer's "Microsoft Direct3D12 (NVIDIA GeForce RTX 3060)": then the group is the name; "Corporation" dropped; vendor words
// dropped from the front while more text follows; a trailing "Graphics" dropped when two words or more stay; a result under
// 3 characters: the full name. "AMD Radeon 890M Graphics (RADV GFX1150)" -> "Radeon 890M", "NVIDIA GeForce RTX 4070 Ti" ->
// "RTX 4070 Ti", "llvmpipe (LLVM 19.1.7, 256 bits)" -> "llvmpipe".
inline std::string gpu_short_name(const std::string& full) {
    auto lower = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    auto vendor = [&](const std::string& w) {
        const std::string l = lower(w);
        return l == "nvidia" || l == "geforce" || l == "amd" || l == "ati" || l == "intel" || l == "apple" || l == "qualcomm" || l == "microsoft";
    };
    auto words = [](const std::string& s) {
        std::vector<std::string> out;
        std::string cur;
        for (char c : s) {
            if (c == ' ' || c == '\t') {
                if (!cur.empty()) out.push_back(cur);
                cur.clear();
            } else {
                cur += c;
            }
        }
        if (!cur.empty()) out.push_back(cur);
        return out;
    };
    std::string outside, inside_vendor;
    for (size_t i = 0; i < full.size();) {
        const char c = full[i];
        if (c == '(' || c == '[') {
            const char close = c == '(' ? ')' : ']';
            size_t j = i + 1;
            int depth = 1;
            while (j < full.size() && depth > 0) {
                if (full[j] == c) ++depth;
                else if (full[j] == close) --depth;
                ++j;
            }
            const std::string group = full.substr(i + 1, (depth == 0 ? j - 1 : j) - (i + 1));
            const std::vector<std::string> gw = words(group);
            if (inside_vendor.empty() && !gw.empty() && vendor(gw[0])) inside_vendor = group;
            i = j;
            continue;
        }
        outside += c;
        ++i;
    }
    std::vector<std::string> w = words(inside_vendor.empty() ? outside : inside_vendor);
    for (size_t i = 0; i < w.size();) {
        if (lower(w[i]) == "corporation" && w.size() > 1) w.erase(w.begin() + static_cast<long>(i));
        else ++i;
    }
    while (w.size() > 1 && vendor(w[0])) w.erase(w.begin());
    if (w.size() > 2 && lower(w.back()) == "graphics") w.pop_back();
    std::string out;
    for (const std::string& x : w) out += (out.empty() ? "" : " ") + x;
    return out.size() < 3 ? full : out;
}

}  // namespace rac2::render
