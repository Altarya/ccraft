#include "scene.h"

#include "gui.h"

gameStateList gameState = 0;
gameScene gameSceneList[3] = {0};

static void *loadingScreenDoc = NULL;

static void setScene(gameStateList _scene) {
    gameState = _scene;
}

static void mainMenuLoad() {
    setScene(MAIN_MENU);
    showMainMenu();
}

static void mainMenuUnload() {
    closeMainMenu();
}

static void gameLoad() {
    setScene(INGAME);
    SDL_Log("Stub");
}

static void gameUnload() {
    SDL_Log("Stub");
}

static void setupLoad() {
    setScene(LOADING);
    SDL_Log("Loading...");

    loadingScreenDoc = loadRmlDoc("./resources/gui/loading_screen.rml");
    setRmlDocDisplay(loadingScreenDoc, true);


    //gameSceneList[INGAME].load();
}

static void setupUnload() {
    setRmlDocDisplay(loadingScreenDoc, false);

    unloadRmlDoc(loadingScreenDoc);
}

void setupScenes() {
    gameSceneList[MAIN_MENU].load = mainMenuLoad;
    gameSceneList[MAIN_MENU].unload = mainMenuUnload;
    gameSceneList[LOADING].load = setupLoad;
    gameSceneList[LOADING].unload = setupUnload;
    gameSceneList[INGAME].load = gameLoad;
    gameSceneList[INGAME].unload = gameUnload;
}