#ifndef PLAYER_CONTROLLER_H
#define PLAYER_CONTROLLER_H

#include <stdbool.h>
#include <stdint.h>

#include <SDL3/SDL.h>

void playerControllerInit(void);
void playerControllerReset(void);
void playerControllerHandleInput(const SDL_Event *event);
void playerControllerUpdate(float deltaTime);

#endif