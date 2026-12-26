#include "gui.h"
#include "camera.h"
#include <RmlUi_Platform_SDL.h>
#include <SDL3_image/SDL_image.h>

#include <fstream>
#include <vector>
#include <cstdint>
#include <cstring>

Rml::Context* context = nullptr;
Rml::ElementDocument* mainMenuDocument = nullptr;
static RmlUi_Renderer_bgfx* renderer = nullptr;
static SystemInterface_SDL* sdlInterface = nullptr;

static bgfx::ShaderHandle cppLoadShader(const char* path)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);

    if (!file)
        return BGFX_INVALID_HANDLE;

    const auto size = file.tellg();

    if (size <= 0)
        return BGFX_INVALID_HANDLE;

    std::vector<char> data(static_cast<size_t>(size));

    file.seekg(0);
    file.read(data.data(), size);

    return bgfx::createShader(bgfx::copy(data.data(), static_cast<uint32_t>(data.size())));
}

RmlUi_Renderer_bgfx::RmlUi_Renderer_bgfx(bgfx::ViewId view, uint16_t width, uint16_t height, const char* vertexShader, const char* fragmentShader) : view_(view), width_(width), height_(height) {
    vertexLayout_
        .begin()
        .add(bgfx::Attrib::Position, 2, bgfx::AttribType::Float)
        .add(bgfx::Attrib::Color0, 4, bgfx::AttribType::Uint8, true)
        .add(bgfx::Attrib::TexCoord0, 2, bgfx::AttribType::Float)
        .end();

    auto vs = cppLoadShader(vertexShader);
    auto fs = cppLoadShader(fragmentShader);

    program_ = bgfx::createProgram(vs, fs, true);

    sampler_ = bgfx::createUniform(
        "s_tex",
        bgfx::UniformType::Sampler
    );

    const uint32_t white = 0xFFFFFFFF;

    whiteTexture_ = bgfx::createTexture2D(
        1, 1,
        false,
        1,
        bgfx::TextureFormat::RGBA8,
        BGFX_TEXTURE_NONE,
        bgfx::copy(&white, sizeof(white))
    );

    Resize(width, height);
}

RmlUi_Renderer_bgfx::~RmlUi_Renderer_bgfx() {
    for (auto& [id, texture] : textures_)
        bgfx::destroy(texture);

    bgfx::destroy(whiteTexture_);
    bgfx::destroy(sampler_);
    bgfx::destroy(program_);
}

void RmlUi_Renderer_bgfx::Resize(uint16_t width, uint16_t height) {
    width_ = width;
    height_ = height;

    bgfx::setViewRect(view_, 0, 0, width, height);

    float projection[16];

    // RmlUi uses a top-left origin.
    bx::mtxOrtho(
        projection,
        0.0f,
        static_cast<float>(width),
        static_cast<float>(height),
        0.0f,
        -1000.0f,
        1000.0f,
        0.0f,
        bgfx::getCaps()->homogeneousDepth
    );

    bgfx::setViewTransform(view_, nullptr, projection);
}

Rml::CompiledGeometryHandle RmlUi_Renderer_bgfx::CompileGeometry(
    Rml::Span<const Rml::Vertex> vertices,
    Rml::Span<const int> indices
) {
    if (vertices.empty() || indices.empty())
        return 0;

    Geometry geometry;

    geometry.vertices.assign(
        vertices.begin(),
        vertices.end()
    );

    geometry.indices.reserve(indices.size());

    for (int index : indices) {
        if (index < 0 ||
            static_cast<size_t>(index) >= vertices.size()) {
            SDL_Log("[RmlUi] Invalid geometry index.");
            return 0;
        }

        geometry.indices.push_back(
            static_cast<uint32_t>(index)
        );
    }

    const auto handle = nextGeometry_++;

    geometries_.emplace(handle, std::move(geometry));

    return handle;
}

void RmlUi_Renderer_bgfx::RenderGeometry(
    Rml::CompiledGeometryHandle handle,
    Rml::Vector2f translation,
    Rml::TextureHandle texture
) {
    auto it = geometries_.find(handle);

    if (it == geometries_.end())
        return;

    const Geometry& geometry = it->second;

    const uint32_t vertexCount =
        static_cast<uint32_t>(geometry.vertices.size());

    const uint32_t indexCount =
        static_cast<uint32_t>(geometry.indices.size());

    if (vertexCount == 0 || indexCount == 0)
        return;

    if (
        bgfx::getAvailTransientVertexBuffer(
            vertexCount,
            vertexLayout_
        ) < vertexCount ||
        bgfx::getAvailTransientIndexBuffer(
            indexCount,
            true
        ) < indexCount
    ) {
        static bool warned = false;

        if (!warned) {
            SDL_Log(
                "[RmlUi] Transient geometry buffer exhausted; "
                "skipping UI geometry."
            );
            warned = true;
        }

        return;
    }

    bgfx::TransientVertexBuffer vertexBuffer;
    bgfx::TransientIndexBuffer indexBuffer;

    bgfx::allocTransientVertexBuffer(
        &vertexBuffer,
        vertexCount,
        vertexLayout_
    );

    bgfx::allocTransientIndexBuffer(
        &indexBuffer,
        indexCount,
        true
    );

    SDL_memcpy(
        vertexBuffer.data,
        geometry.vertices.data(),
        geometry.vertices.size() * sizeof(Rml::Vertex)
    );

    SDL_memcpy(
        indexBuffer.data,
        geometry.indices.data(),
        geometry.indices.size() * sizeof(uint32_t)
    );

    bgfx::setVertexBuffer(0, &vertexBuffer);
    bgfx::setIndexBuffer(&indexBuffer);

    float model[16];

    bx::mtxTranslate(
        model,
        translation.x,
        translation.y,
        0.0f
    );

    bgfx::setTransform(model);

    bgfx::TextureHandle tex = whiteTexture_;

    auto texIt = textures_.find(texture);

    if (texIt != textures_.end())
        tex = texIt->second;

    bgfx::setTexture(0, sampler_, tex);

    if (scissorEnabled_) {
        bgfx::setScissor(
            static_cast<uint16_t>(scissorRegion_.Left()),
            static_cast<uint16_t>(scissorRegion_.Top()),
            static_cast<uint16_t>(scissorRegion_.Width()),
            static_cast<uint16_t>(scissorRegion_.Height())
        );
    }
    else {
        bgfx::setScissor(0, 0, width_, height_);
    }

    bgfx::setState(
        BGFX_STATE_WRITE_RGB |
        BGFX_STATE_WRITE_A |
        BGFX_STATE_BLEND_FUNC(
            BGFX_STATE_BLEND_ONE,
            BGFX_STATE_BLEND_INV_SRC_ALPHA
        )
    );

    bgfx::submit(view_, program_, 0, BGFX_DISCARD_ALL);
}

void RmlUi_Renderer_bgfx::ReleaseGeometry(
    Rml::CompiledGeometryHandle handle
) {
    geometries_.erase(handle);
}

Rml::TextureHandle RmlUi_Renderer_bgfx::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dimensions) {
    if (dimensions.x <= 0 || dimensions.y <= 0)
        return 0;

    const size_t size = static_cast<size_t>(dimensions.x) * static_cast<size_t>(dimensions.y) * 4;

    if (source.size() < size)
        return 0;

    auto texture = bgfx::createTexture2D(
        static_cast<uint16_t>(dimensions.x),
        static_cast<uint16_t>(dimensions.y),
        false,
        1,
        bgfx::TextureFormat::RGBA8,
        BGFX_TEXTURE_NONE,
        bgfx::copy(source.data(), static_cast<uint32_t>(size))
    );

    if (!bgfx::isValid(texture))
        return 0;

    const auto handle = nextTexture_++;

    textures_[handle] = texture;

    return handle;
}

Rml::TextureHandle RmlUi_Renderer_bgfx::LoadTexture(Rml::Vector2i& dimensions, const Rml::String& source) {
    SDL_Surface *image = IMG_Load(source.c_str());
    if (!image) {
        SDL_Log("Unable to load image: %s, err: %s", source.c_str(), SDL_GetError());
        return -1;
    }

    SDL_Surface *convertedImage = SDL_ConvertSurface(image, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(image);
    if (!convertedImage) {
        SDL_Log("Unable to convert image: %s, err: %s", source.c_str(), SDL_GetError());
        return -1;
    }

    const uint16_t width = (uint16_t)convertedImage->w;
    const uint16_t height = (uint16_t)convertedImage->h;

    if (width == 0 || height == 0) {
        SDL_Log("Image: %s is zero pixels wide/tall! That SHOULD NEVER happen! Err: %s", source.c_str(), SDL_GetError());
        SDL_DestroySurface(convertedImage);
        return -1;
    }

    const size_t rowSize = static_cast<size_t>(width) * 4;
    const size_t dataSize = rowSize * height;

    if (dataSize > UINT32_MAX)
    {
        SDL_Log("Image is too large! %s", source.c_str());
        SDL_DestroySurface(convertedImage);
        return 0;
    }

    // Lock the surface if required.
    const bool locked = SDL_MUSTLOCK(convertedImage);

    if (locked && !SDL_LockSurface(convertedImage))
    {
        SDL_Log("Failed to lock image '%s', err: %s",
            source.c_str(), SDL_GetError());

        SDL_DestroySurface(convertedImage);
        return 0;
    }

    std::vector<uint8_t> pixels(dataSize);

    const auto* source_pixels =
        static_cast<const uint8_t*>(convertedImage->pixels);

    for (int y = 0; y < height; ++y)
    {
        std::memcpy(
            pixels.data() + static_cast<size_t>(y) * rowSize,
            source_pixels + static_cast<size_t>(y) * convertedImage->pitch,
            rowSize
        );
    }

    if (locked)
        SDL_UnlockSurface(convertedImage);

    SDL_DestroySurface(convertedImage);

    // Premultiply RGB by alpha for RmlUi's blending convention.
    for (size_t i = 0; i < pixels.size(); i += 4)
    {
        const uint8_t alpha = pixels[i + 3];

        pixels[i + 0] = (pixels[i + 0] * alpha + 127) / 255;
        pixels[i + 1] = (pixels[i + 1] * alpha + 127) / 255;
        pixels[i + 2] = (pixels[i + 2] * alpha + 127) / 255;
    }

    // Upload the image to bgfx.
    const bgfx::Memory* memory = bgfx::copy(
        pixels.data(),
        static_cast<uint32_t>(pixels.size())
    );

    bgfx::TextureHandle texture = bgfx::createTexture2D(
        static_cast<uint16_t>(width),
        static_cast<uint16_t>(height),
        false,
        1,
        bgfx::TextureFormat::RGBA8,
        BGFX_TEXTURE_NONE,
        memory
    );

    if (!bgfx::isValid(texture))
    {
        SDL_Log("Failed to create bgfx texture for '%s'",
            source.c_str());
        return 0;
    }

    // Give RmlUi a handle that maps to our bgfx texture.
    const Rml::TextureHandle handle = nextTexture_++;

    textures_[handle] = texture;

    dimensions.x = width;
    dimensions.y = height;

    SDL_Log("Loaded image: %s", source.c_str());

    return handle;
}

void RmlUi_Renderer_bgfx::ReleaseTexture(Rml::TextureHandle handle) {
    auto it = textures_.find(handle);

    if (it == textures_.end())
        return;

    bgfx::destroy(it->second);
    textures_.erase(it);
}

void RmlUi_Renderer_bgfx::EnableScissorRegion(bool enable) {
    scissorEnabled_ = enable;
}

void RmlUi_Renderer_bgfx::SetScissorRegion(Rml::Rectanglei region) {
    scissorRegion_ = region;
}

void* initRmlUi(void **_rendererptr, void *_window, lua_State *_L) {
    std::string vertexShader = isVulkan ? "resources/shaders/vulkan/vs_rmlui.bin" : "resources/shaders/gl/vs_rmlui.bin";
    std::string fragmentShader = isVulkan ? "resources/shaders/vulkan/fs_rmlui.bin" : "resources/shaders/gl/fs_rmlui.bin";
    renderer = new RmlUi_Renderer_bgfx(
        GUI_VIEW,
        1280,
        720,
        vertexShader.c_str(),
        fragmentShader.c_str()
    );

    *_rendererptr = renderer;

    sdlInterface = new SystemInterface_SDL((SDL_Window*)_window);
    Rml::SetSystemInterface(sdlInterface);

    Rml::SetRenderInterface(renderer);

    if (!Rml::Initialise()) {
        SDL_Log("Failed to initialize RmlUi!");
        return NULL;
    }

    context = Rml::CreateContext(
        "main",
        Rml::Vector2i(1280, 720)
    );

    Rml::LoadFontFace("resources/fonts/Roboto-Regular.ttf");
    Rml::Lua::Initialise(_L);

    mainMenuDocument = context->LoadDocument("./resources/gui/main_menu.rml");

    if (mainMenuDocument) mainMenuDocument->Show();

    SDL_assert(Rml::GetRenderInterface() == renderer);
    SDL_assert(Rml::GetSystemInterface() == sdlInterface);

    return context;
}

void *loadRmlDoc(char *_docName) {
    Rml::ElementDocument *doc = context->LoadDocument(_docName);
    return doc;
}

void setRmlDocDisplay(void *_doc, bool _state) {
    Rml::ElementDocument *doc = (Rml::ElementDocument *)_doc;
    _state ? doc->Show() : doc->Hide();
}

void unloadRmlDoc(void *_doc) {
    Rml::ElementDocument *doc = (Rml::ElementDocument *)_doc;
    doc->Close();
}

void setRmlDocElementProperty(void *_doc, const char *_class, const char *_property, const char *_value) {
    Rml::ElementDocument *doc = (Rml::ElementDocument *)_doc;
    if (doc && _class) {
        Rml::Element* element = doc->GetElementById(_class);
        if (!element) {
            SDL_Log("Class %s not found in %s", _class, doc->GetTitle().c_str());
            return;
        }
        if (!_property) {
            if (!_value) {
                SDL_Log("No value for class %s in %s", _class, doc->GetTitle().c_str());
                return;
            }
            element->SetInnerRML(_value);
            return;
        }
        element->SetProperty(_property, _value);
        return;
    }
    SDL_Log("Invalid document or no class name");
}

void setRmlDocElementDisplay(void *_doc, const char *_class, bool _value) {
    Rml::ElementDocument *doc = (Rml::ElementDocument *)_doc;
    if (doc && _class) {
        Rml::Element* element = doc->GetElementById(_class);
        if (!element) {
            SDL_Log("Class %s not found in %s", _class, doc->GetTitle().c_str());
            return;
        }
        element->SetClass(_class, _value);
        return;
    }
    SDL_Log("Invalid document or no class name");
}

void closeMainMenu() {
    mainMenuDocument->Hide();
}

void showMainMenu() {
    mainMenuDocument->Show();
}

void updateRmlUi(void *_context) {
    Rml::Context* update_context = (Rml::Context*)_context;
    update_context->Update();
    update_context->Render();
}

void shutdownRml() {
    Rml::Shutdown();

    context = nullptr;

    delete renderer;
    renderer = nullptr;

    delete sdlInterface;
    sdlInterface = nullptr;
}

void updateRmlUiInput(void *_context, SDL_Event _event) {
    Rml::Context* update_context = (Rml::Context*)_context;
    if (!update_context)
        return;

    bool result = true;

    switch (_event.type)
    {
        case SDL_EVENT_MOUSE_MOTION: {
            result = update_context->ProcessMouseMove(_event.motion.x, _event.motion.y, SDL_GetModState());
            break;
        }

        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            result = update_context->ProcessMouseButtonDown(RmlSDL::ConvertMouseButton(_event.button.button), RmlSDL::GetKeyModifierState());
            break;
        }

        case SDL_EVENT_MOUSE_BUTTON_UP: {
            result = update_context->ProcessMouseButtonUp(RmlSDL::ConvertMouseButton(_event.button.button), RmlSDL::GetKeyModifierState());
            break;
        }

        case SDL_EVENT_MOUSE_WHEEL: {
            result = update_context->ProcessMouseWheel(_event.wheel.y, RmlSDL::GetKeyModifierState());
            break;
        }

        case SDL_EVENT_KEY_DOWN: {
            result = update_context->ProcessKeyDown(RmlSDL::ConvertKey(_event.key.key), RmlSDL::GetKeyModifierState());
            if (_event.key.key == SDLK_RETURN || _event.key.key == SDLK_KP_ENTER)
                result &= update_context->ProcessTextInput('\n');
            break;
        }

        case SDL_EVENT_KEY_UP: {
            result = update_context->ProcessKeyUp(RmlSDL::ConvertKey(_event.key.key), RmlSDL::GetKeyModifierState());
            break;
        }

        case SDL_EVENT_TEXT_INPUT: {
            result = update_context->ProcessTextInput(Rml::String(_event.text.text));
            break;
        }

        case SDL_EVENT_WINDOW_MOUSE_LEAVE: {
            update_context->ProcessMouseLeave();
            break;
        }
    }
}

void rmlSetElementClass(void* _doc, const char* _id, const char* _className, int _enabled) {
    auto* doc = static_cast<Rml::ElementDocument*>(_doc);

    if (!doc || !_id || !_className) {
        SDL_Log("rmlSetElementClass: Invalid arguments");
        return;
    }

    Rml::Element* element = doc->GetElementById(_id);

    if (!element) {
        SDL_Log("Element '%s' not found in document '%s'",
            _id, doc->GetTitle().c_str());
        return;
    }

    element->SetClass(_className, _enabled != 0);
}