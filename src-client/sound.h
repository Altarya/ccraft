#ifndef SOUNDHED
#define SOUNDHED

#include "commonHeaders.h"

#include <AL/al.h>
#include <AL/alc.h>
#define STB_VORBIS_HEADER_ONLY
#include <stb_vorbis.c>

typedef struct {
    ALuint buffer;
    ALuint source;
    bool active;
} soundObject;

extern ALCdevice* audioDevice;
extern ALCcontext* audioContext;
extern soundObject beep;
extern soundObject boop;

bool audioSystemInit();
void audioSystemShutdown();
ALuint loadSound(const char* _filename, bool _is3D);
void soundPlay(ALuint _sound, float _volume, bool _loop);
void soundStop(ALuint _sound);
void soundFree(ALuint _sound);
void soundFreeAll();

static ALuint guiSoundSource(ALuint _buffer);

#endif