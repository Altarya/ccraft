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
} guiSound;

#define MAX_GUI_SOUNDS 128

static guiSound guiSounds[MAX_GUI_SOUNDS];

extern ALCdevice* audioDevice;
extern ALCcontext* audioContext;
extern guiSound beep;
extern guiSound boop;

bool audioSystemInit();
void audioSystemShutdown();
ALuint loadSound(const char* _filename, bool _is3D);
ALuint guiSoundSource(ALuint _buffer);
void guiSoundPlay(ALuint _sound, float _volume, bool _loop);
void guiSoundStop(ALuint _sound);
void guiSoundFree(ALuint sound);
void guiSoundFreeAll();

#endif