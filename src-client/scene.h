#ifndef SCENEHED
#define SCENEHED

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

extern gameStateList gameState;
extern gameScene gameSceneList[3];
extern int selectedBlockType;
extern int selectedBlockWidth;
extern int selectedBlockHeight;
extern int selectedBlockDepth;
extern int selectedBlockShape;

void setupScenes();

#endif