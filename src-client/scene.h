#ifndef SCENEHED
#define SCENEHED

#include "physics.h"
#include "renderer.h"

typedef enum {
    MAIN_MENU = 0,
    LOADING,
    INGAME,
} gameStateList;

typedef struct {
    void (*load)(void);
    void (*render)(void);
    void (*tick)(void);
    void (*input)(void*);
    void (*unload)(void);
} gameScene;

void scenePortalRegisterRenderable(
    b3BodyId body,
    const GPUMesh *opaqueMesh,
    const GPUMesh *translucentMesh,
    const GPUTexture *texture,
    float boundsRadius
);

extern gameStateList gameState;
extern gameScene gameSceneList[3];
extern int selectedBlockType;
extern int selectedBlockWidth;
extern int selectedBlockHeight;
extern int selectedBlockDepth;
extern int selectedBlockShape;
extern bool theWorldInitialized;

void setupScenes();
void scenePortalUnregisterRenderable(b3BodyId body);
const char *sceneGetSelectedMaterialName(bool *isFluid);

#endif