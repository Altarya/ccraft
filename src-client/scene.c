#include "scene.h"

#include "gui.h"

gameStateList gameState = 0;
gameScene gameSceneList[2] = {0};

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

void setupScenes() {
    gameSceneList[MAIN_MENU].load = mainMenuLoad;
    gameSceneList[MAIN_MENU].unload = mainMenuUnload;
    gameSceneList[INGAME].load = gameLoad;
    gameSceneList[INGAME].unload = gameUnload;
}