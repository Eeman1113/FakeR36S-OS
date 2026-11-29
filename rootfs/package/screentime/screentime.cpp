// FakeR36S-OS Screen Time: how long each game was played, per day and per hour, laid out like
// macOS Screen Time. SDL2 + Dear ImGui (sdlrenderer2), everything drawn by hand on the draw list.
// Data: HOME/.config/fakers36s/playtime.tsv, written by fr-playtime (one line per local hour and game).
// Controls: left/right or L1/R1 day, up/down scroll, X/Y switch the list (games / categories),
// B, Start or Select: back.

#include <SDL.h>
#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO_FILE_WARNINGS
#include "stb_image.h"

#include <sys/stat.h>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <algorithm>
#include <map>
#include <string>
#include <vector>

static std::string HOME = "/home/player";
static std::string FONTS = "/usr/share/fonts";

// ------------------------------------------------------------------ colours ---
static const ImU32 BG       = IM_COL32(30, 30, 30, 255);
static const ImU32 CARD     = IM_COL32(44, 44, 46, 255);
static const ImU32 PILL     = IM_COL32(58, 58, 60, 255);
static const ImU32 TEXT     = IM_COL32(235, 235, 240, 255);
static const ImU32 DIM      = IM_COL32(152, 152, 157, 255);
static const ImU32 FAINT    = IM_COL32(99, 99, 102, 255);
static const ImU32 BAR_GRAY = IM_COL32(72, 72, 74, 255);
static const ImU32 SEP      = IM_COL32(60, 60, 62, 255);

struct Category { const char* name; ImU32 col; };
static const Category CATS[] = {
    {"Nintendo", IM_COL32(10, 132, 255, 255)},
    {"Ports",    IM_COL32(255, 159, 10, 255)},
    {"Sega",     IM_COL32(94, 92, 230, 255)},
    {"Sony",     IM_COL32(48, 209, 88, 255)},
    {"Arcade",   IM_COL32(191, 90, 242, 255)},
    {"Other",    IM_COL32(64, 200, 224, 255)},
};
static const int NCAT = sizeof CATS / sizeof CATS[0];

static int category_of(const std::string& sys) {
    static const char* nin[] = {"nes", "famicom", "fds", "snes", "sfc", "n64", "gb", "gbc", "gba",
                                "virtualboy", "pokemini", "gameandwatch", "nds", nullptr};
    static const char* sega[] = {"megadrive", "genesis", "mastersystem", "gamegear", "sg-1000",
                                 "segacd", "32x", nullptr};
    static const char* sony[] = {"psx", "psp", nullptr};
    static const char* arc[] = {"cps1", "cps2", "cps3", "neogeo", "mame", "fbneo", "arcade", nullptr};
    for (int i = 0; nin[i]; ++i) if (sys == nin[i]) return 0;
    if (sys == "ports") return 1;
    for (int i = 0; sega[i]; ++i) if (sys == sega[i]) return 2;
    for (int i = 0; sony[i]; ++i) if (sys == sony[i]) return 3;
    for (int i = 0; arc[i]; ++i) if (sys == arc[i]) return 4;
    return 5;
}

// --------------------------------------------------------------------- data ---
struct Rec { long long hour; long secs; int game; };
struct Game { std::string rel, sys, name, image; int cat; SDL_Texture* tex = nullptr; bool tried = false; int w = 0, h = 0; };

static std::vector<Game> games;
static std::vector<Rec> recs;
static int tz_min = 0;

static bool read_file(const std::string& path, std::string& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    char buf[8192]; size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    fclose(f);
    return true;
}

static std::string xml_tag(const std::string& s, const char* tag) {
    std::string open = std::string("<") + tag + ">", close = std::string("</") + tag + ">";
    size_t a = s.find(open);
    if (a == std::string::npos) return "";
    a += open.size();
    size_t b = s.find(close, a);
    if (b == std::string::npos) return "";
    std::string v = s.substr(a, b - a);
    // the few entities gamelists use
    const char* ents[][2] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}};
    for (auto& e : ents)
        for (size_t p; (p = v.find(e[0])) != std::string::npos;) v.replace(p, strlen(e[0]), e[1]);
    return v;
}

// "Super Mario Advance 4 (USA) [!].gba" -> "Super Mario Advance 4"
static std::string clean_name(std::string n) {
    size_t dot = n.rfind('.');
    if (dot != std::string::npos && dot > 0) n = n.substr(0, dot);
    for (size_t p; (p = n.find_first_of("([")) != std::string::npos && p > 0;) n = n.substr(0, p);
    while (!n.empty() && n.back() == ' ') n.pop_back();
    return n;
}

static bool file_exists(const std::string& p) { struct stat st; return stat(p.c_str(), &st) == 0; }

// name and art from the system's gamelist.xml, the same places EmulationStation looks
static void resolve_games() {
    std::map<std::string, std::string> lists;
    for (auto& g : games) {
        std::string dir = HOME + "/roms/" + g.sys;
        if (!lists.count(g.sys)) { std::string s; read_file(dir + "/gamelist.xml", s); lists[g.sys] = s; }
        const std::string& gl = lists[g.sys];
        std::string file = g.rel.substr(g.rel.find('/') + 1);
        g.name = clean_name(file);
        std::string esc;   // gamelists store the path XML-escaped ("Ruby &amp; Sapphire")
        for (char ch : file) {
            if (ch == '&') esc += "&amp;"; else if (ch == '<') esc += "&lt;"; else if (ch == '>') esc += "&gt;";
            else if (ch == '"') esc += "&quot;"; else if (ch == '\'') esc += "&apos;"; else esc += ch;
        }
        for (const std::string& key : {"<path>./" + file + "</path>", "<path>./" + esc + "</path>",
                                       "<path>" + dir + "/" + esc + "</path>"}) {
            size_t at = gl.find(key);
            if (at == std::string::npos) continue;
            size_t a = gl.rfind("<game", at), b = gl.find("</game>", at);
            if (a == std::string::npos || b == std::string::npos) break;
            std::string entry = gl.substr(a, b - a);
            std::string nm = xml_tag(entry, "name"), im = xml_tag(entry, "image");
            if (!nm.empty()) g.name = nm;
            if (!im.empty()) g.image = im[0] == '/' ? im : dir + "/" + (im.compare(0, 2, "./") == 0 ? im.substr(2) : im);
            break;
        }
        if (g.image.empty() || !file_exists(g.image)) {
            std::string base = file.substr(0, file.rfind('.'));
            for (const char* ext : {".png", ".jpg"})
                for (const char* sub : {"/images/", "/downloaded_images/"})
                    if (g.image.empty() || !file_exists(g.image)) {
                        std::string p = dir + sub + base + ext;
                        if (file_exists(p)) g.image = p;
                    }
        }
    }
}

static time_t db_mtime = 0;
static void load() {
    // local time is the system time zone (set in ES or System Settings, see /usr/local/bin/timezones)
    time_t now = time(nullptr); struct tm lt; localtime_r(&now, &lt);
    tz_min = (int)(lt.tm_gmtoff / 60);
    std::string s;
    std::string path = HOME + "/.config/fakers36s/playtime.tsv";
    struct stat st;
    if (stat(path.c_str(), &st) == 0) db_mtime = st.st_mtime;
    if (!read_file(path, s)) return;
    std::map<std::string, int> idx;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t nl = s.find('\n', pos);
        if (nl == std::string::npos) nl = s.size();
        std::string line = s.substr(pos, nl - pos);
        pos = nl + 1;
        size_t t1 = line.find('\t'), t2 = t1 == std::string::npos ? t1 : line.find('\t', t1 + 1);
        if (t2 == std::string::npos) continue;
        std::string rel = line.substr(t2 + 1);
        while (!rel.empty() && (rel.back() == '\r' || rel.back() == ' ')) rel.pop_back();
        size_t slash = rel.find('/');
        if (slash == std::string::npos) continue;
        auto it = idx.find(rel);
        int gi;
        if (it == idx.end()) {
            Game g; g.rel = rel; g.sys = rel.substr(0, slash); g.cat = category_of(g.sys);
            gi = (int)games.size(); games.push_back(g); idx[rel] = gi;
        } else gi = it->second;
        recs.push_back({atoll(line.c_str()), atol(line.c_str() + t1 + 1), gi});
    }
    resolve_games();
}

// ----------------------------------------------------------------- dates ---
static long long local_now() { return (long long)time(nullptr) + tz_min * 60LL; }
static long long day_of(long long local) { return local >= 0 ? local / 86400 : (local - 86399) / 86400; }
static int weekday(long long day) { return (int)(((day + 4) % 7 + 7) % 7); }   // 0 = Sunday
static struct tm tm_of_day(long long day) { time_t t = (time_t)(day * 86400); struct tm r; gmtime_r(&t, &r); return r; }

static const char* MONTHS[] = {"January", "February", "March", "April", "May", "June", "July",
                               "August", "September", "October", "November", "December"};
static const char* WDAYS[] = {"Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday"};

// 3h 23m / 18m / 31s, as Screen Time writes them
static std::string dur(long s) {
    char b[32];
    if (s >= 3600) { long m = (s % 3600) / 60; if (m) snprintf(b, sizeof b, "%ldh %ldm", s / 3600, m); else snprintf(b, sizeof b, "%ldh", s / 3600); }
    else if (s >= 60) snprintf(b, sizeof b, "%ldm", s / 60);
    else snprintf(b, sizeof b, "%lds", s);
    return b;
}
static std::string axis(long s) {   // 12h, 30m, 0s
    char b[16];
    if (s == 0) return "0s";
    if (s >= 3600 && s % 3600 == 0) snprintf(b, sizeof b, "%ldh", s / 3600);
    else if (s >= 60) snprintf(b, sizeof b, "%ldm", s / 60);
    else snprintf(b, sizeof b, "%lds", s);
    return b;
}
// a round top for a chart whose half is also a round number
static long nice_top(long max, bool hourly) {
    static const long tops[] = {60, 120, 600, 1200, 1800, 3600, 7200, 14400, 21600, 28800, 43200, 86400};
    for (long t : tops) if (max <= t) return t;
    return hourly ? 3600 : 86400;
}

// ------------------------------------------------------------------ drawing ---
static ImFont* F_REG = nullptr;
static ImFont* F_BOLD = nullptr;
static ImDrawList* DL = nullptr;

static ImVec2 tsize(ImFont* f, float sz, const std::string& s) { return f->CalcTextSizeA(sz, FLT_MAX, 0, s.c_str()); }
static void text(ImFont* f, float sz, float x, float y, ImU32 c, const std::string& s) { DL->AddText(f, sz, ImVec2(x, y), c, s.c_str()); }
static void text_r(ImFont* f, float sz, float xr, float y, ImU32 c, const std::string& s) { text(f, sz, xr - tsize(f, sz, s).x, y, c, s); }
static void text_c(ImFont* f, float sz, float xc, float y, ImU32 c, const std::string& s) { text(f, sz, xc - tsize(f, sz, s).x * 0.5f, y, c, s); }
static std::string fit(ImFont* f, float sz, std::string s, float w) {
    if (tsize(f, sz, s).x <= w) return s;
    while (!s.empty() && tsize(f, sz, s + "...").x > w) s.pop_back();
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s + "...";
}
static void chevron(float x, float y, float h, ImU32 c, int dir) {   // dir: +1 right, -1 left
    float w = h * 0.5f;
    ImVec2 a(x - dir * w * 0.5f, y - h * 0.5f), m(x + dir * w * 0.5f, y), b(x - dir * w * 0.5f, y + h * 0.5f);
    DL->AddLine(a, m, c, 2.0f); DL->AddLine(m, b, c, 2.0f);
}
static void updown(float x, float y, float h, ImU32 c) {   // the ⌃⌄ of a pop-up button
    float w = h * 0.32f, s = h * 0.18f;
    DL->AddLine(ImVec2(x - w, y - s), ImVec2(x, y - h * 0.5f), c, 2.0f); DL->AddLine(ImVec2(x, y - h * 0.5f), ImVec2(x + w, y - s), c, 2.0f);
    DL->AddLine(ImVec2(x - w, y + s), ImVec2(x, y + h * 0.5f), c, 2.0f); DL->AddLine(ImVec2(x, y + h * 0.5f), ImVec2(x + w, y + s), c, 2.0f);
}

static SDL_Renderer* REN = nullptr;
static SDL_Texture* load_tex(const std::string& path, int& w, int& h) {
    int n;
    unsigned char* px = stbi_load(path.c_str(), &w, &h, &n, 4);
    if (!px) return nullptr;
    // box art can be 1000+ px: keep at most 128 px on the long side, nearest sampling is fine at 36 px
    int tw = w, th = h, step = 1;
    while (tw / step > 128 || th / step > 128) ++step;
    tw = w / step; th = h / step;
    std::vector<unsigned char> small((size_t)tw * th * 4);
    for (int y = 0; y < th; ++y)
        for (int x = 0; x < tw; ++x)
            memcpy(&small[((size_t)y * tw + x) * 4], &px[((size_t)y * step * w + x * step) * 4], 4);
    stbi_image_free(px);
    SDL_Texture* t = SDL_CreateTexture(REN, SDL_PIXELFORMAT_ABGR8888, SDL_TEXTUREACCESS_STATIC, tw, th);
    if (!t) return nullptr;
    SDL_UpdateTexture(t, nullptr, small.data(), tw * 4);
    SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    SDL_SetTextureScaleMode(t, SDL_ScaleModeLinear);
    w = tw; h = th;
    return t;
}

// icon: the game's box art, cropped to a square like an app icon; a lettered tile without art
static void icon(float x, float y, float s, Game* g, int cat) {
    if (g && !g->tried) { g->tried = true; if (!g->image.empty()) g->tex = load_tex(g->image, g->w, g->h); }
    if (g && g->tex) {
        ImVec2 uv0(0, 0), uv1(1, 1);
        if (g->w > g->h) { float k = (float)g->h / g->w; uv0.x = (1 - k) / 2; uv1.x = 1 - uv0.x; }
        else if (g->h > g->w) { float k = (float)g->w / g->h; uv0.y = (1 - k) / 2; uv1.y = 1 - uv0.y; }
        DL->AddImageRounded((ImTextureID)(intptr_t)g->tex, ImVec2(x, y), ImVec2(x + s, y + s), uv0, uv1, IM_COL32_WHITE, s * 0.22f);
        return;
    }
    DL->AddRectFilled(ImVec2(x, y), ImVec2(x + s, y + s), CATS[cat].col, s * 0.22f);
    std::string l = g ? g->name.substr(0, 1) : std::string(CATS[cat].name).substr(0, 1);
    float sz = s * 0.5f;
    ImVec2 ts = tsize(F_BOLD, sz, l);
    text(F_BOLD, sz, x + (s - ts.x) / 2, y + (s - ts.y) / 2, IM_COL32_WHITE, l);
}

// ---------------------------------------------------------------------- main ---
int main(int, char**) {
    if (const char* h = getenv("SCREENTIME_HOME")) HOME = h;
    if (const char* f = getenv("SCREENTIME_FONTS")) FONTS = f;
    const char* snap = getenv("SCREENTIME_SNAPSHOT");

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "screentime: SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window* win = SDL_CreateWindow("Screen Time", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 640, 480,
                                       snap ? SDL_WINDOW_HIDDEN : SDL_WINDOW_SHOWN);
    REN = SDL_CreateRenderer(win, -1, SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_ACCELERATED);
    if (!REN) REN = SDL_CreateRenderer(win, -1, 0);
    if (!REN) { fprintf(stderr, "screentime: no renderer: %s\n", SDL_GetError()); return 1; }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui_ImplSDL2_InitForSDLRenderer(win, REN);
    ImGui_ImplSDLRenderer2_Init(REN);
    std::string reg = FONTS + "/Inter_24pt-Medium.ttf", bold = FONTS + "/Inter-SemiBold.ttf";
    F_REG = file_exists(reg) ? io.Fonts->AddFontFromFileTTF(reg.c_str(), 15.0f) : io.Fonts->AddFontDefault();
    F_BOLD = file_exists(bold) ? io.Fonts->AddFontFromFileTTF(bold.c_str(), 17.0f) : F_REG;

    load();

    SDL_GameController* pad = nullptr;
    for (int i = 0; i < SDL_NumJoysticks(); ++i)
        if (SDL_IsGameController(i) && (pad = SDL_GameControllerOpen(i))) break;

    const long long today = day_of(local_now());
    long long sel = today;
    if (const char* d = getenv("SCREENTIME_DAYS_BACK")) sel = today - atoi(d);
    int list_mode = 0;                     // 0 games, 1 categories
    float scroll = snap && getenv("SCREENTIME_SCROLL") ? (float)atof(getenv("SCREENTIME_SCROLL")) : 0, content_h = 1e6f;   // real height after the first frame
    if (const char* m = getenv("SCREENTIME_LIST")) list_mode = atoi(m);

    const Uint32 started = SDL_GetTicks();
    bool armed[SDL_CONTROLLER_BUTTON_MAX] = {};
    int held = -1; Uint32 next_repeat = 0;
    bool running = true;
    int frames = 0;

    auto act = [&](int b) {
        switch (b) {
        case SDL_CONTROLLER_BUTTON_DPAD_LEFT: case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: --sel; break;
        case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: if (sel < today) ++sel; break;
        case SDL_CONTROLLER_BUTTON_DPAD_UP: scroll -= 64; break;
        case SDL_CONTROLLER_BUTTON_DPAD_DOWN: scroll += 64; break;
        case SDL_CONTROLLER_BUTTON_X: case SDL_CONTROLLER_BUTTON_Y: list_mode ^= 1; break;
        }
    };

    while (running) {
        SDL_Event e;
        if (SDL_WaitEventTimeout(&e, 50)) {
            do {
                ImGui_ImplSDL2_ProcessEvent(&e);
                if (e.type == SDL_QUIT) running = false;
                // the press that launched us can still arrive: ignore buttons for a moment, and only
                // act on one that went down here (same as the dashboard)
                if (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button < SDL_CONTROLLER_BUTTON_MAX &&
                    SDL_GetTicks() - started > 700) {
                    armed[e.cbutton.button] = true;
                    act(e.cbutton.button);
                    held = e.cbutton.button; next_repeat = SDL_GetTicks() + 380;
                }
                if (e.type == SDL_CONTROLLERBUTTONUP && e.cbutton.button < SDL_CONTROLLER_BUTTON_MAX) {
                    if (held == e.cbutton.button) held = -1;
                    if (armed[e.cbutton.button] &&
                        (e.cbutton.button == SDL_CONTROLLER_BUTTON_B || e.cbutton.button == SDL_CONTROLLER_BUTTON_START ||
                         e.cbutton.button == SDL_CONTROLLER_BUTTON_BACK)) running = false;
                }
                if (e.type == SDL_KEYDOWN) {
                    switch (e.key.keysym.sym) {
                    case SDLK_ESCAPE: running = false; break;
                    case SDLK_LEFT: act(SDL_CONTROLLER_BUTTON_DPAD_LEFT); break;
                    case SDLK_RIGHT: act(SDL_CONTROLLER_BUTTON_DPAD_RIGHT); break;
                    case SDLK_UP: act(SDL_CONTROLLER_BUTTON_DPAD_UP); break;
                    case SDLK_DOWN: act(SDL_CONTROLLER_BUTTON_DPAD_DOWN); break;
                    case SDLK_y: act(SDL_CONTROLLER_BUTTON_Y); break;
                    }
                }
            } while (SDL_PollEvent(&e));
        }
        if (held >= 0 && SDL_GetTicks() >= next_repeat &&
            (held == SDL_CONTROLLER_BUTTON_DPAD_UP || held == SDL_CONTROLLER_BUTTON_DPAD_DOWN ||
             held == SDL_CONTROLLER_BUTTON_DPAD_LEFT || held == SDL_CONTROLLER_BUTTON_DPAD_RIGHT)) {
            act(held); next_repeat = SDL_GetTicks() + 90;
        }
        scroll = std::max(0.0f, std::min(scroll, std::max(0.0f, content_h - 480)));

        // ---- numbers for the selected day and its week
        const long long wk0 = sel - weekday(sel);
        long week[7] = {0};
        long hour_cat[24][NCAT] = {{0}};
        long day_cat[NCAT] = {0};
        std::map<int, long> per_game;
        for (auto& r : recs) {
            long long d = day_of(r.hour);
            if (d >= wk0 && d < wk0 + 7) week[d - wk0] += r.secs;
            if (d != sel) continue;
            int h = (int)((r.hour - d * 86400) / 3600);
            int c = games[r.game].cat;
            if (h >= 0 && h < 24) hour_cat[h][c] += r.secs;
            day_cat[c] += r.secs;
            per_game[r.game] += r.secs;
        }
        long day_total = 0; for (long v : day_cat) day_total += v;
        long wmax = 0, wsum = 0; int wdays = 0;
        for (int i = 0; i < 7; ++i) {
            wmax = std::max(wmax, week[i]);
            if (wk0 + i <= today) { wsum += week[i]; ++wdays; }
        }
        long avg = wdays ? wsum / wdays : 0;
        long hmax = 0;
        for (int h = 0; h < 24; ++h) { long t = 0; for (int c = 0; c < NCAT; ++c) t += hour_cat[h][c]; hmax = std::max(hmax, t); }

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        DL = ImGui::GetBackgroundDrawList();
        const float W = io.DisplaySize.x;
        const float oy = -scroll;
        DL->AddRectFilled(ImVec2(0, 0), io.DisplaySize, BG);

        // ---- header: title and the  <  Today  >  control
        float y = oy + 12;
        text(F_BOLD, 19, 22, y + 3, TEXT, "Screen Time");
        {
            float pw = 150, ph = 30, px = W - 14 - pw;
            DL->AddRectFilled(ImVec2(px, y), ImVec2(px + pw, y + ph), PILL, 7);
            DL->AddLine(ImVec2(px + 32, y + 7), ImVec2(px + 32, y + ph - 7), FAINT, 1.0f);
            DL->AddLine(ImVec2(px + pw - 32, y + 7), ImVec2(px + pw - 32, y + ph - 7), FAINT, 1.0f);
            chevron(px + 16, y + ph / 2, 13, TEXT, -1);
            chevron(px + pw - 16, y + ph / 2, 13, sel < today ? TEXT : FAINT, +1);
            text_c(F_REG, 17, px + pw / 2, y + 5, TEXT, "Today");
        }

        // ---- the card: day, total, week bars, hour bars, categories
        const float cx = 10, cw = W - 20, cy = oy + 54, ch = 400;
        DL->AddRectFilled(ImVec2(cx, cy), ImVec2(cx + cw, cy + ch), CARD, 12);
        {
            struct tm t = tm_of_day(sel);
            char lbl[64];
            if (sel == today) snprintf(lbl, sizeof lbl, "Today, %d %s", t.tm_mday, MONTHS[t.tm_mon]);
            else if (sel == today - 1) snprintf(lbl, sizeof lbl, "Yesterday, %d %s", t.tm_mday, MONTHS[t.tm_mon]);
            else snprintf(lbl, sizeof lbl, "%s, %d %s", WDAYS[t.tm_wday], t.tm_mday, MONTHS[t.tm_mon]);
            text(F_REG, 15, cx + 14, cy + 12, DIM, lbl);
            text(F_BOLD, 30, cx + 14, cy + 30, TEXT, dur(day_total));
        }

        const float axis_x = cx + cw - 44;          // charts end here, labels to the right
        const float gx0 = cx + 14;
        // week
        {
            const float top = cy + 82, bot = cy + 182;
            long wt = nice_top(wmax, false);
            const float slot = (axis_x - gx0) / 7, bw = slot * 0.56f;
            // "avg" takes the place of the middle label when they would overlap, as on the Mac
            float ya = avg > 0 ? bot - (bot - top) * avg / (float)wt : -1000;
            if (fabsf(ya - (top + bot) / 2) > 16) text(F_REG, 14, axis_x + 6, (top + bot) / 2 - 8, DIM, axis(wt / 2));
            if (fabsf(ya - top) > 16) text(F_REG, 14, axis_x + 6, top - 8, DIM, axis(wt));
            if (fabsf(ya - bot) > 16) text(F_REG, 14, axis_x + 6, bot - 8, DIM, "0s");
            for (int i = 0; i < 7; ++i) {
                float x0 = gx0 + slot * i + (slot - bw) / 2, x1 = x0 + bw;
                if (wk0 + i == sel) {
                    float yb = bot;
                    for (int c = 0; c < NCAT; ++c) {
                        if (!day_cat[c]) continue;
                        float hh = (bot - top) * day_cat[c] / (float)wt;
                        DL->AddRectFilled(ImVec2(x0, yb - hh), ImVec2(x1, yb), CATS[c].col);
                        yb -= hh;
                    }
                } else if (week[i]) {
                    float hh = (bot - top) * week[i] / (float)wt;
                    DL->AddRectFilled(ImVec2(x0, bot - hh), ImVec2(x1, bot), BAR_GRAY);
                }
                const char* L = "SMTWTFS";
                text_c(F_REG, 15, x0 + bw / 2, bot + 6, DIM, std::string(1, L[i]));
            }
            if (avg > 0) {
                DL->AddLine(ImVec2(gx0, ya), ImVec2(axis_x, ya), IM_COL32(110, 110, 114, 255), 1.0f);
                text(F_REG, 14, axis_x + 6, ya - 8, DIM, "avg");
            }
        }
        // hours
        {
            const float top = cy + 228, bot = cy + 306;
            long ht = nice_top(hmax, true);
            const float slot = (axis_x - gx0) / 24, bw = slot * 0.66f;
            text(F_REG, 14, axis_x + 6, top - 8, DIM, axis(ht));
            text(F_REG, 14, axis_x + 6, (top + bot) / 2 - 8, DIM, axis(ht / 2));
            text(F_REG, 14, axis_x + 6, bot - 8, DIM, "0s");
            for (int h = 0; h < 24; ++h) {
                float x0 = gx0 + slot * h + (slot - bw) / 2, x1 = x0 + bw, yb = bot;
                for (int c = 0; c < NCAT; ++c) {
                    if (!hour_cat[h][c]) continue;
                    float hh = std::max(1.5f, (bot - top) * hour_cat[h][c] / (float)ht);
                    DL->AddRectFilled(ImVec2(x0, yb - hh), ImVec2(x1, yb), CATS[c].col);
                    yb -= hh;
                }
            }
            const char* hl[] = {"12 am", "6 am", "12 pm", "6 pm"};
            for (int i = 0; i < 4; ++i) text(F_REG, 15, gx0 + slot * 6 * i, bot + 6, DIM, hl[i]);
        }
        // categories: the top three of the day, spread across like Screen Time's legend
        {
            int order[NCAT]; for (int i = 0; i < NCAT; ++i) order[i] = i;
            std::stable_sort(order, order + NCAT, [&](int a, int b) { return day_cat[a] > day_cat[b]; });
            int n = 0; while (n < 3 && day_cat[order[n]] > 0) ++n;
            const float ly = cy + 344;
            if (n == 0) text(F_REG, 15, cx + 14, ly + 8, DIM, "No games played on this day");
            for (int i = 0; i < n; ++i) {
                const Category& c = CATS[order[i]];
                std::string d = dur(day_cat[order[i]]);
                if (i == 0) { text(F_REG, 16, cx + 14, ly, c.col, c.name); text(F_REG, 16, cx + 14, ly + 21, TEXT, d); }
                else if (i == n - 1 && n == 3) { text_r(F_REG, 16, cx + cw - 14, ly, c.col, c.name); text_r(F_REG, 16, cx + cw - 14, ly + 21, TEXT, d); }
                else { float x = cx + cw * (n == 3 ? 0.52f : 0.55f); text(F_REG, 16, x, ly, c.col, c.name); text(F_REG, 16, x, ly + 21, TEXT, d); }
            }
        }

        // ---- "Updated ..."
        y = cy + ch + 12;
        {
            char b[64] = "No screen time recorded yet";
            if (db_mtime) {
                long long lm = (long long)db_mtime + tz_min * 60LL;
                time_t tt = (time_t)lm; struct tm t; gmtime_r(&tt, &t);
                int h12 = t.tm_hour % 12 == 0 ? 12 : t.tm_hour % 12;
                long long d = day_of(lm);
                const char* when = d == today ? "today" : d == today - 1 ? "yesterday" : nullptr;
                if (when) snprintf(b, sizeof b, "Updated %s at %d:%02d %s", when, h12, t.tm_min, t.tm_hour < 12 ? "am" : "pm");
                else snprintf(b, sizeof b, "Updated %d %s at %d:%02d %s", t.tm_mday, MONTHS[t.tm_mon], h12, t.tm_min, t.tm_hour < 12 ? "am" : "pm");
            }
            text(F_REG, 14, 24, y, DIM, b);
        }
        if (local_now() < 1735689600LL)   // before 2025: the clock has never been set
            text(F_REG, 13, 24, y + 20, IM_COL32(255, 159, 10, 255), "Clock not set: plug the card into a computer to set it");

        // ---- Most Used
        y += 56;
        text(F_BOLD, 19, 22, y + 4, TEXT, "Most Used");
        {
            const char* mode = list_mode ? "Categories" : "Games";
            float tw = tsize(F_BOLD, 17, mode).x, pw = tw + 48, ph = 32, px = W - 14 - pw;
            DL->AddRectFilled(ImVec2(px, y), ImVec2(px + pw, y + ph), PILL, 8);
            text(F_BOLD, 17, px + 14, y + 6, TEXT, mode);
            updown(px + pw - 18, y + ph / 2, 14, TEXT);
        }
        y += 44;
        struct Row { int game; int cat; long secs; };
        std::vector<Row> rows;
        if (list_mode == 0) for (auto& kv : per_game) rows.push_back({kv.first, games[kv.first].cat, kv.second});
        else for (int c = 0; c < NCAT; ++c) if (day_cat[c]) rows.push_back({-1, c, day_cat[c]});
        std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.secs > b.secs; });
        const float rh = 52, lx = cx;
        if (rows.empty()) {
            DL->AddRectFilled(ImVec2(lx, y), ImVec2(lx + cw, y + rh), CARD, 12);
            text(F_REG, 15, lx + 16, y + 17, DIM, "Nothing yet. Play something!");
            y += rh;
        } else {
            DL->AddRectFilled(ImVec2(lx, y), ImVec2(lx + cw, y + rh * rows.size()), CARD, 12);
            const long top = rows[0].secs;
            for (size_t i = 0; i < rows.size(); ++i) {
                float ry = y + rh * i;
                if (ry + rh >= 0 && ry <= 480) {
                    Game* g = rows[i].game >= 0 ? &games[rows[i].game] : nullptr;
                    icon(lx + 12, ry + 8, 36, g, rows[i].cat);
                    std::string name = g ? g->name : CATS[rows[i].cat].name;
                    text(F_REG, 17, lx + 60, ry + 6, TEXT, fit(F_REG, 17, name, cw - 100));
                    std::string d = dur(rows[i].secs);
                    float dw = tsize(F_REG, 14, d).x, maxbar = cw - 60 - 40 - dw - 8;
                    float bl = std::max(8.0f, maxbar * rows[i].secs / (float)top);
                    DL->AddRectFilled(ImVec2(lx + 60, ry + 34), ImVec2(lx + 60 + bl, ry + 40), IM_COL32(86, 86, 90, 255), 3);
                    text(F_REG, 14, lx + 60 + bl + 8, ry + 28, DIM, d);
                    chevron(lx + cw - 18, ry + rh / 2, 12, FAINT, +1);
                    if (i + 1 < rows.size()) DL->AddLine(ImVec2(lx + 60, ry + rh), ImVec2(lx + cw, ry + rh), SEP, 1.0f);
                }
            }
            y += rh * rows.size();
        }
        y += 14;
        text(F_REG, 13, 22, y, FAINT, "Left/Right: day    Up/Down: scroll    X/Y: games or categories    B: back");
        content_h = y + 26 - oy;

        ImGui::Render();
        SDL_SetRenderDrawColor(REN, 30, 30, 30, 255);
        SDL_RenderClear(REN);
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), REN);
        if (snap && ++frames == 3) {   // SCREENTIME_SNAPSHOT=<file.bmp>: save a frame and exit (layout testing)
            int w, h; SDL_GetRendererOutputSize(REN, &w, &h);
            SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
            SDL_RenderReadPixels(REN, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch);
            SDL_SaveBMP(s, snap); SDL_FreeSurface(s);
            running = false;
        }
        SDL_RenderPresent(REN);
    }

    for (auto& g : games) if (g.tex) SDL_DestroyTexture(g.tex);
    if (pad) SDL_GameControllerClose(pad);
    ImGui_ImplSDLRenderer2_Shutdown();
    ImGui_ImplSDL2_Shutdown();
    ImGui::DestroyContext();
    SDL_DestroyRenderer(REN);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
