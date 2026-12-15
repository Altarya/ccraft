#include "window.h"

SDL_Window *gameWindow = NULL;
bool gameIsRunning = true;
struct Mouse mouse;
uint64_t frames = 0;
uint64_t ticks = 0;
uint64_t lastFrame = 0;
uint64_t frameDelta = 0;
uint64_t lastSecond = 0;
uint64_t FPS = 0;
uint64_t TPS = 0;
uint64_t CUC = 0;
uint64_t AUC = 0;
uint64_t nanosecondsPerTick = (1000000000 / 60);
uint64_t tickRemainder = 0;
uint64_t tickTime = 0;
uint64_t last = 0;
double frameDeltaMili = 0.0;
double frameDeltaSec = 0.0;
bool isVulkan = false;

int sdl_init = 0;

static bgfx_swap_chain_t bgfxSwapChain;
static bool bgfxInitialized = false;
static bool bgfxAntialiasingEnabled = false;

int SDLInit(SDL_Window** _window, int* _initState, const char* _windowName, uint _width, uint _height, SDL_WindowFlags _windowFlags) {
    *_initState = SDL_Init(SDL_INIT_VIDEO);
    if (!*_initState) {
        SDL_Log("SDL_Init() Error: %s", SDL_GetError());
        return -1;
    }

    *_window = SDL_CreateWindow(_windowName, _width, _height, _windowFlags);
    if (!*_window) {
        SDL_Log("SDL_CreateWindow() Error: %s", SDL_GetError());
        return -1;
    }

    return 0;
}

bgfx_init_t setup_bgfx(SDL_Window* _window, uint _width, uint _height) {
    SDL_PropertiesID props = SDL_GetWindowProperties(_window);

    uint32_t reset = BGFX_RESET_VSYNC;

    bgfx_init_t init;
    bgfx_init_ctor(&init);

    init.swapChain.width = _width;
    init.swapChain.height = _height;

    init.platformData.type = (bgfx_native_window_handle_type_t)BGFX_RENDERER_TYPE_COUNT;

    bgfx_renderer_type_t renderers[BGFX_RENDERER_TYPE_COUNT];

    uint8_t count = bgfx_get_supported_renderers(
        BGFX_RENDERER_TYPE_COUNT,
        renderers
    );

    for (uint8_t i = 0; i < count; ++i) {
        if (renderers[i] == BGFX_RENDERER_TYPE_VULKAN) {
            isVulkan = true;
            break;
        }
    }

    SDL_Log("Using Vulkan backend: %s",
        isVulkan ? "yes" : "no, will use OpenGL");

    init.type = isVulkan ? BGFX_RENDERER_TYPE_VULKAN : BGFX_RENDERER_TYPE_OPENGL;
    init.debug = true;
    init.diagnostics = BGFX_DIAGNOSTIC_NONE;
    //init.diagnostics = BGFX_DIAGNOSTIC_VERBOSE;

    const char* driver = SDL_GetCurrentVideoDriver();

    if (SDL_strcmp(driver, "x11") == 0) {
        init.swapChain.nwh = (void*)(uintptr_t)SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
        init.swapChain.ndt = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, NULL);
    }
    else if (SDL_strcmp(driver, "wayland") == 0) {
        init.swapChain.nwh = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, NULL);
        init.swapChain.ndt = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, NULL);
    }

    if (!bgfx_init(&init)) {
        SDL_Log("Failed to initialize bgfx.");
        return init;
    }

    bgfxSwapChain = init.swapChain;
    bgfxAntialiasingEnabled = false;
    bgfxInitialized = true;

    bgfx_reset(reset, &bgfxSwapChain);

    return init;
}

bool windowSetAntialiasing(bool enabled) {
    if (!bgfxInitialized || !gameWindow)
        return false;

    if (enabled == bgfxAntialiasingEnabled)
        return true;

    int width = 0;
    int height = 0;

    SDL_GetWindowSizeInPixels(gameWindow, &width, &height);

    if (width <= 0 || height <= 0)
        return false;

    bgfxSwapChain.width = (uint32_t)width;
    bgfxSwapChain.height = (uint32_t)height;

    bgfxSwapChain.flags &= ~BGFX_SWAP_CHAIN_MSAA_MASK;

    if (enabled)
        bgfxSwapChain.flags |= BGFX_SWAP_CHAIN_MSAA_X4;

    bgfx_reset(BGFX_RESET_VSYNC, &bgfxSwapChain);

    bgfxAntialiasingEnabled = enabled;

    return true;
}