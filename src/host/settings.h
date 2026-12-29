// The player's settings, kept between runs in settings.ini in the app's preferences folder
// (~/Library/Application Support/rac2-native/ on macOS): one "key=value" a line.
#pragma once

#include <cstdlib>
#include <cstring>
#include <string>

namespace rac2::host {

struct Settings {
    int aa = 0;     // the picture's anti-aliasing: 0 none, 1 FXAA
    // the gamepad's rumble: 0 off, 1 low (half the game's strength), 2 high (the game's). Kept as vibration=0, low, 1
    int vibration = 2;
    int vibration_percent() const { return vibration <= 0 ? 0 : vibration == 1 ? 50 : 100; }
    int hd_fonts = 1;   // scalable game text, independent of the menu layout
    int hd_icons = 1;   // remastered PlayStation prompts
    int hd_menus = 1;   // full-screen menu presentation, independent of render resolution
    int hud = 0;        // how wide the HUD spreads in a wide picture: 0 4:3 (the original), 1 16:9, 2 21:9, 3 32:9, 4 the picture's width
    // the picture's shape (as rac1-native's Graphics page): 0 4:3 (the original), 1 16:9, 2 Fill Screen (the window's,
    // 4:3 .. 32:9: main.cpp window_aspect); the game's view widens to it (Hor+)
    int aspect = 2;
    int fit = 0;         // a picture of another shape than the window's: 0 black bars, 1 stretched to the window
    // the field of view, kFovs[fov] percent of the original's (both its angles; rc::set_view_fov): 100 the original
    int fov = 5;
    static constexpr int kFovs[] = {75, 80, 85, 90, 95, 100, 105, 110, 115, 120, 130, 140, 150};
    static constexpr int kFovCount = static_cast<int>(sizeof kFovs / sizeof kFovs[0]);
    float fov_scale() const { return static_cast<float>(kFovs[fov < 0 || fov >= kFovCount ? 5 : fov]) / 100.0f; }
    int fullscreen = 0;  // the window: 0 a window, 1 full screen at the display's own resolution (F11 changes it too)
    int monitor = 0;     // the display the window goes on (SDL's list; saved by name)
    std::string monitor_name;
    int window_size = -1;  // the window's size in a window: kSizes' (-1: the display's shape, 85% of its height)
    struct Size {
        int w, h;
    };
    static constexpr Size kSizes[] = {{640, 480},   {854, 480},   {800, 600},   {1024, 576},  {960, 720},   {1024, 768},
                                      {1280, 720},  {1280, 960},  {1366, 768},  {1600, 900},  {1600, 1200}, {1920, 1080},
                                      {2560, 1080}, {2560, 1440}, {3440, 1440}, {3840, 2160}};
    static constexpr int kSizeCount = static_cast<int>(sizeof kSizes / sizeof kSizes[0]);
    // the 3D's resolution, the window's picture times kRenderScales[render_scale] percent (the MRP's frame; the replica's
    // the nearest whole multiple of the GS's)
    int render_scale = 2;
    // the MRP's textures (rac1-native's Texture Detail): 0 Full (every exported mip, the level from the screen), 1 Original
    // (the GS's: what the PS2 had in memory, its mip choice)
    int texture_detail = 0;
    // who draws the levels' world, the ties, shrubs and ground (World Renderer): 0 Classic, the MRP's from the game's chains; 1 Native,
    // the engine's rac/scene (native/world_adapter.h; what has no such drawing keeps the MRP's). RAC2_NATIVE_WORLD wins when set
    int world_renderer = 1;
    // the ambient occlusion (the engine's MXAO and HBAO, docs/mrp-ao.md; the MRP's frame): 0 Off, 1 MXAO, 2 MXAO 1/2 (half
    // resolution), 3 HBAO (the GS core's mode 5: ao_applied); its
    // intensity, kAoIntensities[ao_intensity] percent of its strength
    int ao = 1;
    int ao_intensity = 2;
    static constexpr int kAoIntensities[] = {25, 50, 75, 100, 125};
    int ao_intensity_value() const { return kAoIntensities[ao_intensity < 0 || ao_intensity > 4 ? 2 : ao_intensity]; }
    // Options > Graphics (rac1-native's): 0 Original, the original's picture whatever the additions' rows hold (kept, not
    // reset); 1 Enhanced, the additions as the rows have them. Every addition is applied through it (the *_applied values).
    int graphics = 0;
    int ao_applied() const { return graphics == 0 ? 0 : ao == 3 ? 5 : ao; }  // (the GS core's modes: 3..6 SSAO, SSAO+, HBAO, GTAO)
    // the sun's shadows (Dynamic Shadows) and rays (Sun Rays), docs/mrp-sun.md: 0 Off, 1 Low, 2 Medium, 3 High. No preset turns them on
    int sun_shadows = 0, sun_rays = 0;
    int surface_detail = 0, placed_lights = 0;
    bool materials_available(int running_api) const {
        const char* device = std::getenv("RAC2_GS_DEVICE");
        return graphics != 0 && world_renderer != 0 && running_api == 0 && (!device || std::strcmp(device, "facade") != 0);
    }
    int sun_shadows_applied() const { return graphics == 0 ? 0 : sun_shadows; }
    int sun_rays_applied() const { return graphics == 0 ? 0 : sun_rays; }
    // the Preset row: the additions' rows at once (kPresets: Low, Medium, High); preset() is the one they match, kPresetCount
    // (Custom) for none
    struct Preset {
        int ao, ao_intensity;
    };
    static constexpr Preset kPresets[] = {{0, 2}, {2, 2}, {1, 2}};
    static constexpr int kPresetCount = static_cast<int>(sizeof kPresets / sizeof kPresets[0]);
    int preset() const {
        for (int i = 0; i < kPresetCount; ++i)
            if (kPresets[i].ao == ao && kPresets[i].ao_intensity == ao_intensity) return i;
        return kPresetCount;
    }
    void set_preset(int i) {
        if (i < 0 || i >= kPresetCount) return;
        ao = kPresets[i].ao;
        ao_intensity = kPresets[i].ao_intensity;
    }
    // Level of Detail (rac1-native's): kLods[lod], the distances' slider (src/game/ovl/moby_lod.cpp, world_lod.cpp): 0 the original,
    // 100 no limit; RAC2_LOD wins
    int lod = 0;
    static constexpr int kLods[] = {0, 25, 50, 75, 100};
    static constexpr int kLodCount = static_cast<int>(sizeof kLods / sizeof kLods[0]);
    int lod_value() const { return kLods[lod < 0 || lod >= kLodCount ? 0 : lod]; }
    // the renderer (taken at the next start; RAC2_RENDERER wins): 1 the MRP, always -- no Options row; a file's "replica" is read as the
    // MRP (0, the GS replica, only through RAC2_RENDERER=replica: the debug tools' Rendering tab)
    int renderer = 1;
    // the graphics API (Options > Display > Renderer, only in a Windows build with Direct3D 12; taken at the next start,
    // RAC2_RENDERER=vulkan / d3d12 wins): 0 Vulkan, 1 DirectX 12. Another build keeps the file's value and draws with its own API
    int graphics_api = 0;
    // the GPU (Options > Display > GPU, render/gpu_select.h; taken at the next start, RAC2_GPU wins): the device's full name and UUID,
    // both empty for Automatic. `gpu` is the row's place among GraphicsMenu's values (not saved: made from these two)
    std::string gpu_name, gpu_uuid;
    int gpu = 0;
    // the video driver (Options > Display > Video Driver, Linux only; taken at the next start, SDL_VIDEO_DRIVER wins): 0 Automatic
    // (SDL's: Wayland in a Wayland session), 1 Wayland, 2 X11 (through XWayland). X11 is for a PC where GNOME composes on
    // another GPU than the monitor's and closes a full-screen Wayland game (tools/linux/61-mutter-primary-gpu.rules.example)
    int video_driver = 0;
    static constexpr const char* kVideoDrivers[] = {"auto", "wayland", "x11"};
    static constexpr int kRenderScales[] = {50, 75, 100, 125, 150, 175, 200};
    // Pause on Focus Loss (rac::ui::FocusHold): the game held while the window does not have the focus, once it has had it. Off by
    // default (Daino, 2026-12-20)
    int focus_pause = 0;
    int vsync = 1;       // the present waits for the display's refresh: 0 off (no wait, may tear), 1 on
    // the window's frames a second at most (kFpsCaps), V-Sync off; with V-Sync on only 30 applies (the display paces the
    // window, and the game's vsyncs on its refresh: display_pace.h)
    int fps_cap = 5;
    static constexpr int kFpsCaps[] = {30, 60, 120, 144, 240, 0};  // (0: unlimited)
    int fps_cap_value() const { return kFpsCaps[fps_cap < 0 || fps_cap > 5 ? 5 : fps_cap]; }
    // the cap the window applies: with V-Sync on, a timer's slots would drift from the refresh (the pictures 1 or 3
    // refreshes of a 120 Hz display), so only a cap below the game's 60 a second
    int fps_cap_applied() const {
        const int c = fps_cap_value();
        return vsync != 0 && (c == 0 || c >= 60) ? 0 : c;
    }
    // Options > Display > Game Speed (accessibility, as the 2016 remake's): the game in play at kGameSpeeds[game_speed] percent
    // of its speed, its vsyncs that much fewer a second (game.h GameThread::set_player_speed); the menus, the loads, the movies
    // and the cutscenes at full speed
    int game_speed = 0;
    static constexpr int kGameSpeeds[] = {100, 90, 80, 70, 60, 50};
    static constexpr int kGameSpeedCount = static_cast<int>(sizeof kGameSpeeds / sizeof kGameSpeeds[0]);
    int game_speed_value() const { return kGameSpeeds[game_speed < 0 || game_speed >= kGameSpeedCount ? 0 : game_speed]; }
    // Options > Advanced > Skip Cutscenes (rac1-native's): 0 Original (the game's rule: from the second planet on, only when it allows it), 1 Always
    int skip_cutscenes = 0;
    // Options > Advanced > Intro Movies (rac3-native's): 0 Original, 1 Skip the front end's movies that play by themselves
    int skip_intro = 0;
    // Options > Advanced > Fades: 0 Original, 1 Fast (the fades to black without their frames)
    int fades = 0;
    // Options > Advanced > Buy All Ammo: the vendor's entry that buys all the ammo missing
    int vendor_buy_all = 0;
    // Options > Advanced > Quick Select Rings: 0 the game's one, 1 three
    int quick_rings = 0;
    // Options > Advanced > Tap Triangle (rac1-native's quick_tap): 0 Off, 1 the last two items, 2 the last three
    int quick_tap = 0;
    int quick_tap_slots() const { return quick_tap <= 0 ? 0 : quick_tap + 1; }
    // Options > Gameplay > LaserMines (game/hero/laser_mines.h): 1 in the quick select
    int laser_mines = 0;
    // Options > Audio and Language > Audio Mix (rac1-native's): 0 Original, the SPU2's 16-bit mix; 1 High Precision, the voices
    // summed in float with a limiter at the end. Speakers, kAudioChannels[audio_speakers]: Stereo, 5.1, 7.1. Only what is heard changes.
    // RAC2_AUDIO_MIX=original|hp and RAC2_AUDIO_CHANNELS=2|6|8 win
    int audio_mix = 0;
    int audio_speakers = 0;
    static constexpr int kAudioChannels[] = {2, 6, 8};
    int audio_channels() const { return kAudioChannels[audio_speakers < 0 || audio_speakers > 2 ? 0 : audio_speakers]; }
    // Options > Gameplay, the bug fixes (docs/bug-fixes.md): 0 the original's behaviour, 1 fixed
    int bugfix_museum_exit = 0;
    int bugfix_sinking = 0;
    int bugfix_outfit_message = 0;
    int bugfix_camera_shots = 0;
    int bugfix_aranos_wrench = 0;
    int bugfix_silent_lines = 0;
    // Options > Gameplay > Fireboots (game/hero/fireboots.h): 1 worn
    int fireboots = 0;
    // where Ratchet & Clank 1's saves are (rac1-native's memcard folder, or its game folder): RC2's free weapons for them
    // (rc::mc_set_rc1_saves); empty: rac1-native's default place
    std::string rc1_saves;
    // whether they are looked for at all (no row: settings.ini only)
    int earlier_saves = 1;
    // Options > Language (runtime/kernel/languages.h): the texts' language, kTextLanguages[text_language] (the game's byte:
    // 0 English, 2 French, 3 German, 4 Spanish, 5 Italian), and the voices': 0 the same as the texts, else
    // kVoiceLanguages[voice_language] (6 Japanese: ours). Kept as text_language=en .. / voice_language=same, en ..
    int text_language = 0;
    int voice_language = 0;
    // Options > Audio and Language > Corrected Texts (runtime/kernel/corrected_texts.h): the European disc's corrections; off by default
    int corrected_texts = 0;
    static constexpr int kTextLanguages[] = {0, 2, 3, 4, 5};
    static constexpr int kTextLanguageCount = 5;
    static constexpr int kVoiceLanguages[] = {-1, 0, 2, 3, 4, 5, 6};
    static constexpr int kVoiceLanguageCount = 7;
    int text_language_value() const { return kTextLanguages[text_language < 0 || text_language >= kTextLanguageCount ? 0 : text_language]; }
    int voice_language_value() const { return kVoiceLanguages[voice_language < 0 || voice_language >= kVoiceLanguageCount ? 0 : voice_language]; }

    // the HUD's box (rc::set_hud_aspect): 0 the original
    float hud_aspect() const { return hud == 1 ? 16.0f / 9.0f : hud == 2 ? 64.0f / 27.0f : hud == 3 ? 32.0f / 9.0f : hud == 4 ? 1.0e6f : 0.0f; }
    // its number in settings.ini and RAC2_HUD, and back: 3 was the picture's width before 32:9 came, and stays it (32:9 is 4)
    static int hud_number(int value) { return value == 3 ? 4 : value == 4 ? 3 : value < 0 || value > 4 ? 0 : value; }
    // a HUD value the picture (`picture_aspect`, main.cpp window_aspect) shows differently from the others: 16:9, 21:9 and 32:9
    // only when narrower than the picture (else they are Fit Screen's). The menus list those only; a value chosen before
    // (another display) stays, shown as it is
    static bool hud_supported(int value, float picture_aspect) {
        constexpr float kSlack = 0.01f;
        if (value == 1) return 16.0f / 9.0f < picture_aspect - kSlack;
        if (value == 2) return 64.0f / 27.0f < picture_aspect - kSlack;
        if (value == 3) return 32.0f / 9.0f < picture_aspect - kSlack;
        return true;
    }

    // From the file (missing or unreadable: the defaults). False when there is no file.
    bool load();
    // A brand new install (no settings.ini, and `controls_path`, written at every first start, not there either: a player from
    // before who never changed an option keeps English): the texts in the system's language `system` ("it", "fr" ..:
    // platform::system_language) when the disc has it. Call it after a load() that found no file. True when it is new: save()
    // then, or the next start would not know.
    bool first_start(const std::string& controls_path, const std::string& system);
    // To the file; false (and a message) when it cannot be written.
    bool save() const;

    // The file's path (empty: none).
    static std::string path();
};

}  // namespace rac2::host
