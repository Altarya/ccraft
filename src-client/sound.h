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
    bool is3D;
} soundObject;

extern ALCdevice* audioDevice;
extern ALCcontext* audioContext;
extern soundObject beep;
extern soundObject boop;

bool audioSystemInit();
void audioSystemShutdown();
soundObject loadSound(const char* _filename, bool _is3D);
void soundPlay(soundObject _sound, float _volume, bool _loop);
void soundStop(soundObject _sound);
void newSoundSource(soundObject *_sound);
void updateSoundSource(ALuint _source, vec3 _pos, vec3 _vel);
void updateSoundListener(vec3 _pos, vec3 _vel, ALfloat *_orientation);
void soundFree(const soundObject *_sound);
void soundFreeAll();

#endif