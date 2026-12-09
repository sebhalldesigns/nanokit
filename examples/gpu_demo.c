/* Window + WebGPU + NanoVG smoke demo: shapes and text, resizable. */
#include <SDL3/SDL.h>
#include <render/gpu.h>
#include <render/nvg_wgpu.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    /* --shot out.bmp: headless, render one frame offscreen to a file, no window. */
    bool headless = argc > 2 && !strcmp(argv[1], "--shot");
    SDL_Window *win = NULL;
    if (!headless)
    {
        if (!SDL_Init(SDL_INIT_VIDEO)) { return 1; }
        win = SDL_CreateWindow("nanokit gpu_demo", 900, 600, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    }
    static nk_gpu_t gpu;
    if ((!headless && !win) || !nk_gpu_init(&gpu, win, 900, 600)) { fprintf(stderr, "gpu init failed\n"); return 1; }
    NVGcontext *vg = nvg_wgpu_create(gpu.device, gpu.queue, gpu.format);
    int font = nvgCreateFont(vg, "ui", "C:/Windows/Fonts/segoeui.ttf");
    const float clear[4] = { 0.10f, 0.11f, 0.13f, 1.0f };
    bool run = true;
    uint64_t t0 = SDL_GetTicksNS(); int first = 1;
    while (run)
    {
        SDL_Event e;
        while (win && SDL_PollEvent(&e))
        {
            if (e.type == SDL_EVENT_QUIT) { run = false; }
            if (e.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) { nk_gpu_resize(&gpu, e.window.data1, e.window.data2); }
        }
        WGPUTextureView v = nk_gpu_begin_frame(&gpu);
        if (!v) { SDL_Delay(10); continue; }
        float dpr = win ? SDL_GetWindowPixelDensity(win) : 1.0f;
        nvg_wgpu_set_target(vg, v, gpu.width, gpu.height, clear);
        nvgBeginFrame(vg, gpu.width / dpr, gpu.height / dpr, dpr);
        nvgBeginPath(vg); nvgRect(vg, 0, 0, 2000, 48); nvgFillColor(vg, nvgRGB(40, 44, 52)); nvgFill(vg);
        nvgBeginPath(vg); nvgRoundedRect(vg, 16, 72, 160, 36, 6); nvgFillColor(vg, nvgRGB(60, 120, 220)); nvgFill(vg);
        nvgBeginPath(vg); nvgRoundedRect(vg, 16.5f, 72.5f, 160, 36, 6); nvgStrokeColor(vg, nvgRGB(120, 170, 255)); nvgStrokeWidth(vg, 1); nvgStroke(vg);
        nvgBeginPath(vg); nvgCircle(vg, 300, 90, 30); nvgMoveTo(vg, 300, 90); nvgCircle(vg, 300, 90, 15); nvgPathWinding(vg, NVG_HOLE); nvgFillColor(vg, nvgRGB(220, 160, 40)); nvgFill(vg);
        if (font >= 0)
        {
            nvgFontFaceId(vg, font); nvgFontSize(vg, 18); nvgFillColor(vg, nvgRGB(235, 235, 240));
            nvgText(vg, 16, 30, "nanokit gpu_demo", NULL);
            nvgFontSize(vg, 15);
            nvgTextBox(vg, 16, 150, 360, "NanoVG on WebGPU: rounded rects, strokes, concave fills and wrapped text drawn with our own backend.", NULL);
        }
        nvgEndFrame(vg);
        if (headless) { nk_gpu_save_frame_bmp(&gpu, argv[2]); run = false; }
        nk_gpu_end_frame(&gpu);
        if (first) { first = 0; printf("first frame: %.1f ms after loop start\n", (SDL_GetTicksNS() - t0) / 1e6); }
    }
    nvg_wgpu_delete(vg);
    nk_gpu_shutdown(&gpu);
    if (win) { SDL_Quit(); }
    return 0;
}
