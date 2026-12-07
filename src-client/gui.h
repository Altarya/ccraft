#ifndef GUIHED
#define GUIHED

#ifdef __cplusplus
extern "C" {
#endif
    #include "window.h"
    #include "luaengine.h"
#ifdef __cplusplus
}
    #include <RmlUi/Core/Core.h>
    #include <RmlUi/Debugger.h>
    #include <RmlUi/Core/RenderInterface.h>
    #include <RmlUi/Lua.h>
    #define RMLUI_SDL_VERSION_MAJOR 3
    #include <RmlUi/Core/Context.h>
    #include <RmlUi/Core/ElementDocument.h>
    #include <bgfx/bgfx.h>
    #define BX_CONFIG_DEBUG true
    #include <bx/math.h>
#endif

#ifdef __cplusplus
class RmlUi_Renderer_bgfx : public Rml::RenderInterface
{
public:
    RmlUi_Renderer_bgfx(
        bgfx::ViewId view,
        uint16_t width,
        uint16_t height,
        const char* vertexShader,
        const char* fragmentShader
    );

    ~RmlUi_Renderer_bgfx();

    void Resize(uint16_t width, uint16_t height);

    Rml::CompiledGeometryHandle CompileGeometry(
        Rml::Span<const Rml::Vertex> vertices,
        Rml::Span<const int> indices
    ) override;

    void RenderGeometry(
        Rml::CompiledGeometryHandle geometry,
        Rml::Vector2f translation,
        Rml::TextureHandle texture
    ) override;

    void ReleaseGeometry(
        Rml::CompiledGeometryHandle geometry
    ) override;

    Rml::TextureHandle LoadTexture(
        Rml::Vector2i& dimensions,
        const Rml::String& source
    ) override;

    Rml::TextureHandle GenerateTexture(
        Rml::Span<const Rml::byte> source,
        Rml::Vector2i dimensions
    ) override;

    void ReleaseTexture(
        Rml::TextureHandle texture
    ) override;

    void EnableScissorRegion(bool enable) override;

    void SetScissorRegion(
        Rml::Rectanglei region
    ) override;

private:
    struct Geometry
    {
        bgfx::VertexBufferHandle vertexBuffer;
        bgfx::IndexBufferHandle indexBuffer;
    };

    bgfx::ViewId view_;

    uint16_t width_;
    uint16_t height_;

    bgfx::VertexLayout vertexLayout_;

    bgfx::ProgramHandle program_;
    bgfx::UniformHandle sampler_;
    bgfx::TextureHandle whiteTexture_;

    Rml::CompiledGeometryHandle nextGeometry_ = 1;
    Rml::TextureHandle nextTexture_ = 1;

    std::unordered_map<Rml::CompiledGeometryHandle, Geometry> geometries_;
    std::unordered_map<Rml::TextureHandle, bgfx::TextureHandle> textures_;

    bool scissorEnabled_ = false;
    Rml::Rectanglei scissorRegion_;
};
extern "C" {
#endif
void* initRmlUi(void **_rendererptr, void *_window, lua_State *_L);
void updateRmlUi(void *_context);
void shutdownRml();
void updateRmlUiInput(void *_context, SDL_Event _event);
void *loadRmlDoc(char *_docName);
void setRmlDocDisplay(void *_doc, bool _state);
void setRmlDocElementProperty(void *_doc, const char *_class, const char *_property, const char *_value);
void setRmlDocElementDisplay(void *_doc, const char *_class, bool _value);
void rmlSetElementClass(void* _doc, const char* _id, const char* _className, int _enabled);
void unloadRmlDoc(void *_doc);
void closeMainMenu();
void showMainMenu();
#ifdef __cplusplus
}
#endif

#endif