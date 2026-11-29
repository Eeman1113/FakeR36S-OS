#include <SDL2/SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include <fstream>
#include <vector>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fcntl.h>
#include <unistd.h>
#include <alsa/asoundlib.h>

const char* ALSA_MIXER_NAME = "Headphone";
const char* ALSA_CARD = "GA36mbAudio";

int get_brightness() {
    return 5;
}
void set_brightness(int brightness) {
    std::ofstream file("/sys/class/backlight/backlight/brightness");
    if (file.is_open()) {
        file << brightness;
    }
}

long get_alsa_volume() {
    long min, max, vol = 0;
    snd_mixer_t *handle;
    snd_mixer_selem_id_t *sid;

    snd_mixer_open(&handle, 0);
    snd_mixer_attach(handle, ALSA_CARD);
    snd_mixer_selem_register(handle, NULL, NULL);
    snd_mixer_load(handle);

    snd_mixer_selem_id_alloca(&sid);
    snd_mixer_selem_id_set_index(sid, 0);
    snd_mixer_selem_id_set_name(sid, ALSA_MIXER_NAME);

    snd_mixer_elem_t* elem = snd_mixer_find_selem(handle, sid);
    if (elem) {
        snd_mixer_selem_get_playback_volume_range(elem, &min, &max);
        snd_mixer_selem_get_playback_volume(elem, SND_MIXER_SCHN_FRONT_LEFT, &vol);
        vol = (vol * 100) / max;
    }
    snd_mixer_close(handle);
    return vol;
}
void set_alsa_volume(long volume) {
    long min, max;
    snd_mixer_t *handle;
    snd_mixer_selem_id_t *sid;

    snd_mixer_open(&handle, 0);
    snd_mixer_attach(handle, ALSA_CARD);
    snd_mixer_selem_register(handle, NULL, NULL);
    snd_mixer_load(handle);

    snd_mixer_selem_id_alloca(&sid);
    snd_mixer_selem_id_set_index(sid, 0);
    snd_mixer_selem_id_set_name(sid, ALSA_MIXER_NAME);

    snd_mixer_elem_t* elem = snd_mixer_find_selem(handle, sid);
    if (elem) {
        snd_mixer_selem_get_playback_volume_range(elem, &min, &max);
        long scaled_vol = (volume * max) / 100;
        snd_mixer_selem_set_playback_volume_all(elem, scaled_vol);
    }
    snd_mixer_close(handle);
}
bool get_alsa_mute() {
    int switch_state = 1;
    snd_mixer_t *handle;
    snd_mixer_selem_id_t *sid;

    snd_mixer_open(&handle, 0);
    snd_mixer_attach(handle, ALSA_CARD);
    snd_mixer_selem_register(handle, NULL, NULL);
    snd_mixer_load(handle);

    snd_mixer_selem_id_alloca(&sid);
    snd_mixer_selem_id_set_index(sid, 0);
    snd_mixer_selem_id_set_name(sid, ALSA_MIXER_NAME);

    snd_mixer_elem_t* elem = snd_mixer_find_selem(handle, sid);
    if (elem && snd_mixer_selem_has_playback_switch(elem)) {
        snd_mixer_selem_get_playback_switch(elem, SND_MIXER_SCHN_FRONT_LEFT, &switch_state);
    }
    snd_mixer_close(handle);

    return (switch_state == 0); // 0 = muted, 1 = unmuted
}

void set_alsa_mute(bool mute) {
    snd_mixer_t *handle;
    snd_mixer_selem_id_t *sid;

    snd_mixer_open(&handle, 0);
    snd_mixer_attach(handle, ALSA_CARD);
    snd_mixer_selem_register(handle, NULL, NULL);
    snd_mixer_load(handle);

    snd_mixer_selem_id_alloca(&sid);
    snd_mixer_selem_id_set_index(sid, 0);
    snd_mixer_selem_id_set_name(sid, ALSA_MIXER_NAME);

    snd_mixer_elem_t* elem = snd_mixer_find_selem(handle, sid);
    if (elem && snd_mixer_selem_has_playback_switch(elem)) {
        snd_mixer_selem_set_playback_switch_all(elem, mute ? 0 : 1);
    }
    snd_mixer_close(handle);
}



// ------------------------------------------------------------ date & time ---
// /usr/local/bin/timezones lists the zones and, through doas, sets the zone (kept on HOME so an
// OS update does not reset it) and the clock (system time and the battery-backed RTC).
static std::string sh_out(const char* cmd) {
    std::string out;
    if (FILE* p = popen(cmd, "r")) {
        char buf[4096]; size_t n;
        while ((n = fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
        pclose(p);
    }
    while (!out.empty() && (out.back() == '\n' || out.back() == ' ')) out.pop_back();
    return out;
}

struct Zones {
    std::vector<std::string> regions;                  // Africa, America, ..., UTC
    std::vector<std::vector<std::string>> cities;      // per region: Abidjan, ... ("" for UTC)
    int region = 0, city = 0;

    void load() {
        regions.clear(); cities.clear();
        std::string all = sh_out("/usr/local/bin/timezones available"), cur = sh_out("/usr/local/bin/timezones current");
        size_t pos = 0;
        while (pos <= all.size() && !all.empty()) {
            size_t c = all.find(',', pos); if (c == std::string::npos) c = all.size();
            std::string z = all.substr(pos, c - pos); pos = c + 1;
            if (z.empty()) continue;
            size_t sl = z.find('/');
            std::string r = sl == std::string::npos ? z : z.substr(0, sl), ci = sl == std::string::npos ? "" : z.substr(sl + 1);
            if (regions.empty() || regions.back() != r) { regions.push_back(r); cities.push_back({}); }
            cities.back().push_back(ci);
            if (z == cur) { region = (int)regions.size() - 1; city = (int)cities.back().size() - 1; }
        }
    }
    std::string name(int r, int c) const {
        return cities[r][c].empty() ? regions[r] : regions[r] + "/" + cities[r][c];
    }
    void apply() {
        std::string cmd = "doas /usr/local/bin/timezones set '" + name(region, city) + "'";
        system(cmd.c_str());
        tzset();   // re-read /etc/localtime so the clock shown here follows at once
    }
};

// move the clock by `delta` seconds (minutes granularity, like any clock setting)
static void shift_clock(long delta) {
    time_t t = time(nullptr) + delta;
    struct tm lt; localtime_r(&t, &lt);
    char when[32]; strftime(when, sizeof when, "%Y-%m-%d %H:%M", &lt);
    std::string cmd = std::string("doas /usr/local/bin/timezones settime '") + when + "'";
    system(cmd.c_str());
}

void section_headear(const char* text) {
    float windowWidth = ImGui::GetWindowSize().x;
    float textWidth = ImGui::CalcTextSize(text).x;

    ImGui::SetCursorPosX((windowWidth - textWidth) * 0.5f);
    ImGui::Text("%s", text);
    ImGui::Separator();
    ImGui::Spacing();
}

int main(int argc, char* argv[]) {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        return -1;
    }

    SDL_Window* window = SDL_CreateWindow("System Settings",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        640, 480, SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI);

    SDL_Renderer* renderer = SDL_CreateRenderer(window, -1,
        SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_ACCELERATED);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;

    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;

    ImGui_ImplSDL2_InitForSDLRenderer(window, renderer);
    ImGui_ImplSDLRenderer2_Init(renderer);

    ImGui::GetStyle().FontScaleMain = 1.65;

    SDL_GameController* controller = nullptr;
    for (int i = 0; i < SDL_NumJoysticks(); ++i) {
        if (SDL_IsGameController(i)) {
            controller = SDL_GameControllerOpen(i);
            if (controller) break;
        }
    }

    // Settings Values
    int display_brightness = get_brightness();
    int current_volume = get_alsa_volume();
    bool current_mute = get_alsa_mute();
    Zones zones; zones.load();


    bool running = true;
    while (running) {
        SDL_Event event;

        // wake twice a second even without input, so the clock on screen keeps ticking
        if (SDL_WaitEventTimeout(&event, 500)) {
            do {
                ImGui_ImplSDL2_ProcessEvent(&event);
                if (event.type == SDL_QUIT) {
                    running = false;
                }
            } while (SDL_PollEvent(&event));
        }

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(io.DisplaySize);
        ImGuiWindowFlags window_flags = ImGuiWindowFlags_NoDecoration |
                                        ImGuiWindowFlags_NoMove |
                                        ImGuiWindowFlags_NoSavedSettings;

        ImGui::Begin("Settings", nullptr, window_flags);
        ImGui::Text("System Settings");
        ImGui::Separator();
        ImGui::Spacing();

        section_headear("Display");
        if (ImGui::SliderInt("Brightness", &display_brightness, 1, 10)) {
            set_brightness(display_brightness);
        }

        section_headear("Audio Settings");
        if (ImGui::SliderInt("Master Volume", &current_volume, 0, 100)) {
            set_alsa_volume(current_volume);

            if (current_mute && current_volume > 0) {
                current_mute = false;
                set_alsa_mute(current_mute);
            }
        }

        if (ImGui::Checkbox("Global Mute", &current_mute)) {
            set_alsa_mute(current_mute);
        }

        section_headear("Date & Time");
        {
            time_t now = time(nullptr); struct tm lt; localtime_r(&now, &lt);
            char buf[64]; strftime(buf, sizeof buf, "%A %d %B %Y, %H:%M:%S", &lt);
            ImGui::Text("%s", buf);
        }
        if (!zones.regions.empty()) {
            if (ImGui::BeginCombo("Region", zones.regions[zones.region].c_str())) {
                for (int i = 0; i < (int)zones.regions.size(); ++i)
                    if (ImGui::Selectable(zones.regions[i].c_str(), i == zones.region)) {
                        if (i != zones.region) { zones.region = i; zones.city = 0; zones.apply(); }
                    }
                ImGui::EndCombo();
            }
            const auto& cs = zones.cities[zones.region];
            if (!cs[0].empty() && ImGui::BeginCombo("City", cs[zones.city].c_str())) {
                for (int i = 0; i < (int)cs.size(); ++i)
                    if (ImGui::Selectable(cs[i].c_str(), i == zones.city)) {
                        if (i != zones.city) { zones.city = i; zones.apply(); }
                    }
                ImGui::EndCombo();
            }
        } else {
            ImGui::TextDisabled("no time zone data");
        }
        ImGui::Text("Correct the clock:");
        if (ImGui::Button("-1 h")) shift_clock(-3600);
        ImGui::SameLine(); if (ImGui::Button("-1 min")) shift_clock(-60);
        ImGui::SameLine(); if (ImGui::Button("+1 min")) shift_clock(60);
        ImGui::SameLine(); if (ImGui::Button("+1 h")) shift_clock(3600);

        // FakeR36S-OS: removed the unimplemented "System Settings" and "Input Settings"
        // placeholder buttons (they had no code behind them upstream yet).
        ImGui::Spacing();
        if (ImGui::Button("Exit Application")) {
            running = false;
        }

        ImGui::End();

        ImGui::Render();
        SDL_SetRenderDrawColor(renderer, 45, 45, 45, 255);
        SDL_RenderClear(renderer);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer);
        SDL_RenderPresent(renderer);
    }

    if (controller) SDL_GameControllerClose(controller);

    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();

    return 0;
}
