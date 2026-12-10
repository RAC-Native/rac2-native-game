// The debug tools' Profiler tab and overlay (openly invented; after rac1-native's dev_profiler.cpp): what
// src/profiler/host_profiler.h measured. The host frame's time over the last frames, each thread's stages side by side
// (a stacked bar per thread, a sortable table), the GPU's time, the bottleneck, the threads' CPU time and the memory.
#include "dev_profiler.h"

#include <platform/platform.h>
#include "rac_game/prof.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <string>
#include <vector>

namespace rac2::devtools {

namespace {

int g_window = 300;  // the frames the averages and the graph cover
bool g_overlay = false;
std::string g_export_msg;
int g_sort_col = 2;  // the table's order (its column, descending)
bool g_sort_desc = true;

double mb(uint64_t b) { return static_cast<double>(b) / (1024.0 * 1024.0); }

ImU32 with_alpha(ImU32 c, float a) { return (c & 0x00ffffffu) | (static_cast<ImU32>(std::clamp(a, 0.0f, 1.0f) * 255.0f) << 24); }

std::string stamp_name(const char* ext) {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    char b[64] = "rac2_profile";
    if (platform::local_time(t, &tm)) std::strftime(b, sizeof b, "rac2_profile_%Y%m%d_%H%M%S", &tm);
    return std::string(b) + ext;
}

// the GPU's time a host frame: its lanes' (the command buffers read back), as RAC2's own profiler summed them
double gpu_lanes(const prof::Summary& m) {
    double t = 0;
    for (int g = 0; g < prof::kGpuLaneCount; ++g) t += m.gpu_lane[g];
    return t;
}
// the game's vsyncs a second (the engine's `steps` are the vsyncs a host frame: RAC_PROF_VSYNC)
double vsync_rate(const prof::Summary& m) { return m.period_avg > 0 ? m.steps * 1000.0 / m.period_avg : 0.0; }

// a frame's busy time on one thread (its stages that are not waits)
double lane_busy(const prof::FrameRec& r, int lane) {
    double b = 0;
    for (int s = 0; s < prof::kStageCount; ++s)
        if (prof::stage_lane(s) == lane && !prof::stage_info(s).wait) b += r.cpu[s];
    return b;
}

// The last `n` host frames: the period (white), the game thread's busy time (blue), the GPU's (orange); 60 / 30 fps.
void frame_graph(int n, float height, bool labels) {
    const int have = prof::history_size();
    n = std::min(n, have);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = std::max(100.0f, ImGui::GetContentRegionAvail().x);
    ImGui::Dummy(ImVec2(w, height));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + height), IM_COL32(0, 0, 0, 120));
    if (n < 2) return;
    std::vector<double> sorted;
    sorted.reserve(static_cast<size_t>(n));
    for (int k = have - n; k < have; ++k) sorted.push_back(prof::history_at(k).period);
    std::sort(sorted.begin(), sorted.end());
    const double top = std::max(20.0, sorted[static_cast<size_t>(n - 1)] * 1.1);
    auto y_of = [&](double ms) { return p0.y + height - static_cast<float>(std::min(ms, top) / top) * height; };
    for (double line : {1000.0 / 60.0, 1000.0 / 30.0}) {
        if (line > top) continue;
        dl->AddLine(ImVec2(p0.x, y_of(line)), ImVec2(p0.x + w, y_of(line)), IM_COL32(255, 255, 255, 50));
        if (labels) {
            char t[32];
            std::snprintf(t, sizeof t, "%.1f ms", line);
            dl->AddText(ImVec2(p0.x + 2, y_of(line) - 13), IM_COL32(255, 255, 255, 90), t);
        }
    }
    const float dx = w / static_cast<float>(n - 1);
    std::vector<ImVec2> pp, pw, pg;
    for (int i = 0; i < n; ++i) {
        const prof::FrameRec& r = prof::history_at(have - n + i);
        const float x = p0.x + dx * static_cast<float>(i);
        pp.emplace_back(x, y_of(r.period));
        pw.emplace_back(x, y_of(lane_busy(r, prof::kLaneGame)));
        pg.emplace_back(x, y_of(r.gpu_lane[prof::kGpuGs] + r.gpu_lane[prof::kGpuWindow]));
    }
    dl->AddPolyline(pg.data(), static_cast<int>(pg.size()), IM_COL32(255, 150, 40, 230), 0, 1.5f);
    dl->AddPolyline(pw.data(), static_cast<int>(pw.size()), IM_COL32(80, 170, 255, 230), 0, 1.5f);
    dl->AddPolyline(pp.data(), static_cast<int>(pp.size()), IM_COL32(240, 240, 240, 255), 0, 1.5f);
    if (labels) {
        char t[64];
        std::snprintf(t, sizeof t, "%.0f ms", top);
        dl->AddText(ImVec2(p0.x + w - 50, p0.y + 1), IM_COL32(255, 255, 255, 110), t);
    }
    if (ImGui::IsMouseHoveringRect(p0, ImVec2(p0.x + w, p0.y + height))) {
        const int i = std::clamp(static_cast<int>(std::lround((ImGui::GetIO().MousePos.x - p0.x) / dx)), 0, n - 1);
        const prof::FrameRec& r = prof::history_at(have - n + i);
        ImGui::SetTooltip("host frame %llu: %.2f ms (%.0f fps)\ngame thread busy %.2f ms\nGPU %.2f ms (GS %.2f, window %.2f)\nvsyncs %d",
                          static_cast<unsigned long long>(r.index), r.period, r.period > 0 ? 1000.0 / r.period : 0.0, lane_busy(r, prof::kLaneGame),
                          r.gpu_lane[prof::kGpuGs] + r.gpu_lane[prof::kGpuWindow], r.gpu_lane[prof::kGpuGs], r.gpu_lane[prof::kGpuWindow], r.steps);
    }
}

// One thread's stacked bar: its stages' times, scaled to `scale` ms over the width.
void stacked_bar(const char* label, int lane, const prof::Summary& m, double scale, float height, float label_w) {
    ImGui::TextUnformatted(label);
    ImGui::SameLine(label_w);
    const ImVec2 p0 = ImGui::GetCursorScreenPos();
    const float w = std::max(100.0f, ImGui::GetContentRegionAvail().x);
    ImGui::Dummy(ImVec2(w, height));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p0, ImVec2(p0.x + w, p0.y + height), IM_COL32(0, 0, 0, 100));
    if (scale <= 0) return;
    float x = p0.x;
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    auto seg = [&](double ms, ImU32 col, const char* name, bool wait) {
        if (ms <= 0) return;
        const float sw = static_cast<float>(ms / scale) * w;
        const ImVec2 a(x, p0.y), b(std::min(x + sw, p0.x + w), p0.y + height);
        dl->AddRectFilled(a, b, wait ? with_alpha(col, 0.45f) : col);
        if (sw > 3) dl->AddLine(ImVec2(b.x, a.y), ImVec2(b.x, b.y), IM_COL32(0, 0, 0, 160));
        if (sw > 60 && height >= 14) {
            char t[64];
            std::snprintf(t, sizeof t, "%.1f", ms);
            dl->AddText(ImVec2(a.x + 3, a.y + (height - ImGui::GetTextLineHeight()) * 0.5f), IM_COL32(0, 0, 0, 220), t);
        }
        if (mouse.x >= a.x && mouse.x < b.x && mouse.y >= a.y && mouse.y < b.y) ImGui::SetTooltip("%s: %.3f ms%s", name, ms, wait ? " (waiting)" : "");
        x += sw;
    };
    if (lane < 0) {  // (the GPU)
        const ImU32 cols[prof::kGpuLaneCount] = {IM_COL32(255, 150, 40, 255), IM_COL32(200, 110, 60, 255)};
        for (int g = 0; g < prof::kGpuLaneCount; ++g) seg(m.gpu_lane[g], cols[g], prof::gpu_lane_name(g), false);
        return;
    }
    for (int s = 0; s < prof::kStageCount; ++s)
        if (prof::stage_lane(s) == lane) seg(m.cpu[s], prof::stage_info(s).color, prof::stage_info(s).name, prof::stage_info(s).wait);
}

void bars(const prof::Summary& m, float height, bool all) {
    const double scale = std::max(m.period_avg, gpu_lanes(m));
    const float label_w = height >= 14 ? 120.0f : 70.0f;
    for (int l = 0; l < prof::kLaneCount; ++l) {
        if (!all && m.lane_busy[l] + m.lane_wait[l] < 0.001) continue;
        stacked_bar(prof::lane_name(l), l, m, scale, height, label_w);
    }
    stacked_bar("GPU", -1, m, scale, height, label_w);
}

void summary_lines(const prof::Summary& m) {
    ImGui::Text("%.1f fps   host frame %.2f ms  (min %.2f  max %.2f  p99 %.2f)   1%% low %.1f fps", m.fps, m.period_avg, m.period_min, m.period_max, m.period_p99,
                m.low1_fps);
    ImGui::Text("Game: %.2f vsyncs a second (%.2f a host frame)   GPU: %.2f ms a host frame (the GS %.2f, the window %.2f)", vsync_rate(m), m.steps, gpu_lanes(m),
                m.gpu_lane[prof::kGpuGs], m.gpu_lane[prof::kGpuWindow]);
    if (m.gpu_kernel >= 0) {
        ImGui::SameLine();
        ImGui::TextDisabled("  the kernel's account: %.2f ms (%.0f %% busy)", m.gpu_kernel, prof::resources().gpu_busy_pct);
    }
    const ImVec4 col = m.steps > 0 && vsync_rate(m) < 58.5 ? ImVec4(1.0f, 0.6f, 0.25f, 1.0f) : ImVec4(0.6f, 0.9f, 0.6f, 1.0f);
    ImGui::TextColored(col, "%s", m.bound_text.c_str());
    if (!prof::resources().gpu_note.empty()) ImGui::TextDisabled("GPU timings: %s", prof::resources().gpu_note.c_str());
}

void stage_table(const prof::Summary& m) {
    const ImGuiTableFlags tf = ImGuiTableFlags_Sortable | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY;
    if (!ImGui::BeginTable("stages", 5, tf, ImVec2(0, 22.0f * 12))) return;
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableSetupColumn("Thread", ImGuiTableColumnFlags_WidthStretch, 1.2f);
    ImGui::TableSetupColumn("Stage", ImGuiTableColumnFlags_WidthStretch, 3.0f);
    ImGui::TableSetupColumn("ms", ImGuiTableColumnFlags_PreferSortDescending | ImGuiTableColumnFlags_DefaultSort, 1.0f);
    ImGui::TableSetupColumn("max", ImGuiTableColumnFlags_PreferSortDescending, 1.0f);
    ImGui::TableSetupColumn("% time", ImGuiTableColumnFlags_PreferSortDescending, 1.0f);
    ImGui::TableHeadersRow();
    if (ImGuiTableSortSpecs* ss = ImGui::TableGetSortSpecs(); ss != nullptr && ss->SpecsCount > 0) {
        g_sort_col = ss->Specs[0].ColumnIndex;
        g_sort_desc = ss->Specs[0].SortDirection == ImGuiSortDirection_Descending;
    }
    std::vector<int> rows;
    int top = -1;
    for (int s = 0; s < prof::kStageCount; ++s) {
        if (m.cpu_max[s] < 0.001) continue;
        rows.push_back(s);
        if (!prof::stage_info(s).wait && (top < 0 || m.cpu[s] > m.cpu[top])) top = s;
    }
    auto key = [&m](int s, int col) -> double {
        switch (col) {
            case 0: return -prof::stage_lane(s) * 100.0 - s;
            case 2: return m.cpu[s];
            case 3: return m.cpu_max[s];
            case 4: return m.cpu[s];
            default: return -s;
        }
    };
    std::stable_sort(rows.begin(), rows.end(), [&](int a, int b) { return g_sort_desc ? key(a, g_sort_col) > key(b, g_sort_col) : key(a, g_sort_col) < key(b, g_sort_col); });
    for (int s : rows) {
        const prof::StageInfo& si = prof::stage_info(s);
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("%s", prof::lane_name(prof::stage_lane(s)));
        ImGui::TableNextColumn();
        const ImVec2 c = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(c.x, c.y + 3), ImVec2(c.x + 10, c.y + 13), si.color);
        ImGui::Dummy(ImVec2(14, 0));
        ImGui::SameLine();
        if (si.wait) ImGui::TextDisabled("%s", si.name);
        else ImGui::TextUnformatted(si.name);
        ImGui::TableNextColumn();
        if (s == top) ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "%.3f", m.cpu[s]);
        else ImGui::Text("%.3f", m.cpu[s]);
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", m.cpu_max[s]);
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", m.period_avg > 0 ? 100.0 * m.cpu[s] / m.period_avg : 0.0);
    }
    for (int g = 0; g < prof::kGpuLaneCount; ++g) {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextDisabled("GPU");
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(prof::gpu_lane_name(g));
        ImGui::TableNextColumn();
        ImGui::Text("%.3f", m.gpu_lane[g]);
        ImGui::TableNextColumn();
        ImGui::TableNextColumn();
        ImGui::Text("%.1f", m.period_avg > 0 ? 100.0 * m.gpu_lane[g] / m.period_avg : 0.0);
    }
    ImGui::EndTable();
}

void threads_section(const prof::Summary& m) {
    const prof::Resources& R = prof::resources();
    ImGui::Text("Process: %.0f %% of one core (%d logical CPUs: %.1f %% of the machine)", R.process_cpu_pct, R.cpus, R.process_cpu_pct / std::max(1, R.cpus));
    if (ImGui::BeginTable("lanes", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupColumn("Thread (a host frame)");
        ImGui::TableSetupColumn("busy ms");
        ImGui::TableSetupColumn("waits ms");
        ImGui::TableSetupColumn("% busy");
        ImGui::TableHeadersRow();
        for (int l = 0; l < prof::kLaneCount; ++l) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (l == m.lane_bound) ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "%s", prof::lane_name(l));
            else ImGui::TextUnformatted(prof::lane_name(l));
            ImGui::TableNextColumn();
            ImGui::Text("%.3f", m.lane_busy[l]);
            ImGui::TableNextColumn();
            ImGui::Text("%.3f", m.lane_wait[l]);
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", m.period_avg > 0 ? 100.0 * m.lane_busy[l] / m.period_avg : 0.0);
        }
        ImGui::EndTable();
    }
    ImGui::TextDisabled("Every thread of the process (CPU %% of one core, sampled twice a second):");
    if (ImGui::BeginTable("threads", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_ScrollY, ImVec2(0, 22.0f * 8))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Thread", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("id", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("CPU %", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableHeadersRow();
        for (const prof::ThreadRow& t : R.threads) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (t.ours) ImGui::TextUnformatted(t.name.c_str());
            else ImGui::TextDisabled("%s", t.name.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%llu", static_cast<unsigned long long>(t.tid));
            ImGui::TableNextColumn();
            ImGui::Text("%.1f", t.cpu_pct);
        }
        ImGui::EndTable();
    }
}

void memory_section() {
    const prof::Resources& R = prof::resources();
    ImGui::Text("Process: resident %.0f MB (peak %.0f MB), address space %.0f MB", mb(R.rss), mb(R.rss_peak), mb(R.virt));
    ImGui::TextDisabled("The EE's RAM (32 MB), its scratchpad and the IOP's RAM: fixed, inside the resident memory");
    ImGui::Text("GPU: %s (%s)", R.gpu_name.c_str(), R.gpu_driver.c_str());
    if (R.vk_budget)
        ImGui::Text("Vulkan (VK_EXT_memory_budget): device-local heaps %.0f MB, this process uses %.0f MB of its %.0f MB budget", mb(R.vk_heap_size), mb(R.vk_heap_usage),
                    mb(R.vk_heap_budget));
    if (R.mtl_mem)
        ImGui::Text("Metal: this process has %.0f MB allocated on the device, of a recommended working set of %.0f MB", mb(R.mtl_allocated),
                    mb(R.mtl_working_set));
    if (R.drm) {
        ImGui::Text("Kernel (%s): this process %.0f MB in VRAM, %.0f MB in GTT (system memory the GPU maps)", R.drm_driver.c_str(), mb(R.drm_vram), mb(R.drm_gtt));
        if (R.dev_vram_total > 0)
            ImGui::Text("Device: VRAM %.0f / %.0f MB used, GTT %.0f / %.0f MB (every process)", mb(R.dev_vram_used), mb(R.dev_vram_total), mb(R.dev_gtt_used), mb(R.dev_gtt_total));
        if (R.gpu_busy_pct >= 0) ImGui::Text("GPU busy with this process: %.0f %% (the kernel's account)", R.gpu_busy_pct);
    }
    if (!R.drm && !R.vk_budget) ImGui::TextDisabled("(the driver gives no GPU memory figures)");
}

}  // namespace

void tab_profiler() {
    prof::request();  // (recorded while the tab is shown)
    if (ImGui::Checkbox("Overlay", &g_overlay)) prof::set_pinned(g_overlay);
    ImGui::SameLine();
    bool fr = prof::frozen();
    if (ImGui::Checkbox("Freeze", &fr)) prof::set_frozen(fr);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(160);
    ImGui::SliderInt("frames", &g_window, 30, prof::history_capacity());
    ImGui::SameLine();
    if (ImGui::Button("Export CSV")) {
        const std::string f = stamp_name(".csv");
        g_export_msg = prof::export_csv(f.c_str(), g_window) ? "wrote " + f : "could not write " + f;
    }
    ImGui::SameLine();
    if (prof::trace_active()) {
        ImGui::BeginDisabled();
        ImGui::Button("Tracing...");
        ImGui::EndDisabled();
    } else if (ImGui::Button("Chrome trace (300 frames)")) {
        prof::trace_start(stamp_name(".json").c_str(), 300);
    }
    if (!g_export_msg.empty()) ImGui::TextDisabled("%s", g_export_msg.c_str());
    if (const std::string ts = prof::trace_status(); !ts.empty()) ImGui::TextDisabled("Chrome trace: %s", ts.c_str());

    const prof::Summary m = prof::summarize(g_window);
    if (m.frames == 0) {
        ImGui::TextDisabled("Recording: the numbers come with the next frames.");
        return;
    }
    summary_lines(m);
    frame_graph(g_window, 110.0f, true);
    ImGui::TextColored(ImVec4(0.94f, 0.94f, 0.94f, 1), "host frame");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(0.31f, 0.67f, 1, 1), "game thread busy");
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, 0.59f, 0.16f, 1), "GPU");
    ImGui::TextDisabled("Each thread's stages a host frame (faded: waits), on one scale:");
    bars(m, 18.0f, true);
    stage_table(m);
    if (ImGui::CollapsingHeader("Threads", ImGuiTreeNodeFlags_DefaultOpen)) threads_section(m);
    if (ImGui::CollapsingHeader("Memory", ImGuiTreeNodeFlags_DefaultOpen)) memory_section();
}

void profiler_overlay() {
    static bool env_done = false;  // (RAC2_PROFILER_OVERLAY=1: the overlay on from the start)
    if (!env_done) {
        env_done = true;
        if (const char* e = std::getenv("RAC2_PROFILER_OVERLAY"); e != nullptr && std::atoi(e) != 0) {
            g_overlay = true;
            prof::set_pinned(true);
        }
    }
    if (!g_overlay) return;
    const prof::Summary m = prof::summarize(120);
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - 8, vp->WorkPos.y + 8), ImGuiCond_Always, ImVec2(1, 0));
    ImGui::SetNextWindowSize(ImVec2(440, 0), ImGuiCond_Always);
    ImGui::SetNextWindowBgAlpha(0.6f);
    if (ImGui::Begin("profiler overlay", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav)) {
        if (m.frames == 0) {
            ImGui::TextDisabled("profiler: recording");
        } else {
            ImGui::Text("%.1f fps  %.2f ms (max %.1f, 1%% low %.0f fps)  game %.1f vsync/s", m.fps, m.period_avg, m.period_max, m.low1_fps, vsync_rate(m));
            ImGui::TextColored(ImVec4(1, 0.85f, 0.3f, 1), "%s", m.bound_text.c_str());
            frame_graph(120, 46.0f, false);
            bars(m, 8.0f, false);
        }
    }
    ImGui::End();
}

}  // namespace rac2::devtools
