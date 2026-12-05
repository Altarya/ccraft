#include <stb_vorbis.c>
#include "sound.h"

bool compareSounds(const soundObject *a, const soundObject *b) {
    return a->buffer == b->buffer;
}

#define T vec_sound, soundObject
#define i_eq compareSounds
#include <stc/vec.h>

ALCdevice* audioDevice = NULL;
ALCcontext* audioContext = NULL;
soundObject beep = {0};
soundObject boop = {0};

static uint64_t guiSoundCount = 0;

vec_sound sounds;

bool audioSystemInit() {
    audioDevice = alcOpenDevice(NULL);
    if (!audioDevice) {
        SDL_Log("OpenAL: Failed to open audio device\n");
        return false;
    }

    audioContext = alcCreateContext(audioDevice, NULL);
    if (!audioContext) {
        SDL_Log("OpenAL: Failed to create context\n");
        alcCloseDevice(audioDevice);
        audioDevice = NULL;
        return false;
    }

    if (!alcMakeContextCurrent(audioContext)) {
        SDL_Log("OpenAL: Failed to make context current\n");

        alcDestroyContext(audioContext);
        alcCloseDevice(audioDevice);

        audioContext = NULL;
        audioDevice = NULL;

        return false;
    }

    // Configure the listener.
    alListener3f(AL_POSITION, 0.0f, 0.0f, 0.0f);
    alListener3f(AL_VELOCITY, 0.0f, 0.0f, 0.0f);

    ALfloat orientation[] =
    {
        0.0f, 0.0f, -1.0f, // Forward
        0.0f, 1.0f,  0.0f  // Up
    };

    alListenerfv(AL_ORIENTATION, orientation);

    sounds = vec_sound_init();

    SDL_Log("OpenAL: Initialized successfully");

    alDopplerFactor(1.0f);

    return true;
}

void audioSystemShutdown() {
    if (audioContext) {
        alcMakeContextCurrent(NULL);
        alcDestroyContext(audioContext);
        audioContext = NULL;
    }

    if (audioDevice) {
        alcCloseDevice(audioDevice);
        audioDevice = NULL;
    }
    vec_sound_drop(&sounds);
}

soundObject loadSound(const char* _filename, bool _is3D) {
    int channels;
    int sampleRate;
    short* samples;

    soundObject sound = {0};

    int sampleCount = stb_vorbis_decode_filename(_filename, &channels, &sampleRate, &samples);

    if (sampleCount < 0) {
        SDL_Log("Audio: Failed to decode OGG: %s", _filename);
        return sound;
    }

    ALenum format;

    if (channels == 1)
        format = AL_FORMAT_MONO16;
    else if (channels == 2)
        format = AL_FORMAT_STEREO16;
    else {
        SDL_free(samples);
        SDL_Log("Sound %s has too many channels and thus cannot be loaded!", _filename);
        return sound;
    }

    alGenBuffers(1, &sound.buffer);
    alBufferData(sound.buffer, format, samples, sampleCount * channels * sizeof(short), sampleRate);

    SDL_free(samples);

    vec_sound_push(&sounds, sound);

    sound.is3D = _is3D;
    newSoundSource(&sound);

    return sound;
}

void soundPlay(soundObject _sound, float _volume, bool _loop) {
    alSourcef(_sound.source, AL_GAIN, _volume);
    if (_loop) alSourcei(_sound.source, AL_LOOPING, AL_TRUE);
    alSourcePlay(_sound.source);
}

void soundStop(soundObject _sound) {
    alSourceStop(_sound.source);
}

void soundFree(const soundObject *_sound) {
    vec_sound_iter i = vec_sound_find(&sounds, *_sound);

    alSourceStop(_sound->source);
    alDeleteSources(1, &_sound->source);
    alDeleteBuffers(1, &_sound->buffer);

    vec_sound_erase_at(&sounds, i);
}

void soundFreeAll() {
    while (vec_sound_size(&sounds) > 1) {
        const soundObject *sound = vec_sound_at(&sounds, 0);
        soundFree(sound);
        vec_sound_erase_at(&sounds, vec_sound_begin(&sounds));
    }
}

void updateSoundSource(ALuint _source, vec3 _pos, vec3 _vel) {
    alSourcefv(_source, AL_POSITION, _pos);
    alSourcefv(_source, AL_VELOCITY, _vel);
}

void updateSoundListener(vec3 _pos, vec3 _vel, ALfloat *_orientation) {
    alListenerfv(AL_POSITION, _pos);
    alListenerfv(AL_VELOCITY, _vel);
    alListenerfv(AL_ORIENTATION, _orientation);
}

void newSoundSource(soundObject *_sound) {
    alGenSources(1, &_sound->source);
    alSourcei(_sound->source, AL_BUFFER, _sound->buffer);

    alSourcei(_sound->source, AL_SOURCE_RELATIVE, _sound->is3D ? AL_FALSE : AL_TRUE);
    alSource3f(_sound->source, AL_POSITION, 0, 0, 0);
    alSourcef(_sound->source, AL_ROLLOFF_FACTOR, 0);
}