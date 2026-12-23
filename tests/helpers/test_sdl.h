#pragma once

#ifdef HAVE_SDL2

#include <SDL2/SDL.h>

#include <cstdlib>
#include <string>

#include "test_gui_chrome_common.h"

struct SdlDummy {
    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    int w = 800;
    int h = 600;
    int drawableW = 0;
    int drawableH = 0;
    bool ok = false;
    std::string prevVideo;
    std::string prevAudio;
    bool hadVideo = false;
    bool hadAudio = false;

    SdlDummy(int w = 800, int h = 600) : w(w), h(h) {
        if (const char* p = std::getenv("SDL_VIDEODRIVER")) {
            prevVideo = p;
            hadVideo = true;
        }
        if (const char* p = std::getenv("SDL_AUDIODRIVER")) {
            prevAudio = p;
            hadAudio = true;
        }
        ::setenv("SDL_VIDEODRIVER", "dummy", 1);
        ::setenv("SDL_AUDIODRIVER", "dummy", 1);

        if (SDL_Init(SDL_INIT_VIDEO) != 0)
            return;

        win = SDL_CreateWindow("maestro-test", 0, 0, w, h, SDL_WINDOW_HIDDEN);
        if (!win)
            return;

        ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
        if (!ren)
            ren = SDL_CreateRenderer(win, -1, 0);
        ok = (ren != nullptr);
        if (ren)
            SDL_GetRendererOutputSize(ren, &drawableW, &drawableH);
        if (drawableW <= 0 || drawableH <= 0) {
            drawableW = w;
            drawableH = h;
        }
    }

    ~SdlDummy() {
        if (ren) SDL_DestroyRenderer(ren);
        if (win) SDL_DestroyWindow(win);

        SDL_Quit();
        if (hadVideo)
            ::setenv("SDL_VIDEODRIVER", prevVideo.c_str(), 1);
        else
            ::unsetenv("SDL_VIDEODRIVER");

        if (hadAudio)
            ::setenv("SDL_AUDIODRIVER", prevAudio.c_str(), 1);
        else
            ::unsetenv("SDL_AUDIODRIVER");
    }
};

inline bool readPixel(SDL_Renderer* r, int x, int y, GuiColor& out) {
    Uint32 v = 0;
    SDL_Rect rc{x, y, 1, 1};
    if (SDL_RenderReadPixels(r, &rc, SDL_PIXELFORMAT_ARGB8888, &v,sizeof v) != 0)
        return false;

    out = GuiColor{static_cast<uint8_t>((v >> 16) & 0xFF),
                   static_cast<uint8_t>((v >> 8) & 0xFF),
                   static_cast<uint8_t>(v & 0xFF), 0xFF};
    return true;
}

inline bool inkExtent(SDL_Renderer* r, int col0, int col1, int y0, int y1, int cw, const GuiColor& bg, int& top, int& bot) {
    top = -1;
    bot = -1;
    for (int y = y0; y < y1; ++y) {
        bool ink = false;
        for (int c = col0; c < col1 && !ink; ++c)
            for (int dx = 0; dx < cw && !ink; ++dx) {
                GuiColor p{};
                if (!readPixel(r, c * cw + dx, y, p)) continue;
                if (p != bg) ink = true;
            }
        if (ink) {
            if (top < 0) top = y;
            bot = y;
        }
    }
    return top >= 0;
}

inline bool colorExtent(SDL_Renderer* r, int px, int y0, int y1, const GuiColor& want, int& top, int& bot) {
    top = -1;
    bot = -1;
    for (int y = y0; y < y1; ++y) {
        GuiColor p{};
        if (!readPixel(r, px, y, p))
            continue;

        if (p == want) {
            if (top < 0) top = y;
            bot = y;
        }
    }
    return top >= 0;
}

#endif
