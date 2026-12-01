#include <stb_vorbis.c>
#include "sound.h"

ALCdevice* audioDevice = NULL;
ALCcontext* audioContext = NULL;
guiSound beep = {0};
guiSound boop = {0};

static uint64_t guiSoundCount = 0;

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

    SDL_Log("OpenAL: Initialized successfully");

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
}

ALuint loadSound(const char* _filename, bool _is3D) {
    int channels;
    int sampleRate;
    short* samples;

    int sampleCount = stb_vorbis_decode_filename(_filename, &channels, &sampleRate, &samples);

    if (sampleCount < 0) {
        SDL_Log("Audio: Failed to decode OGG: %s", _filename);
        return 0;
    }

    ALenum format;

    if (channels == 1)
        format = AL_FORMAT_MONO16;
    else if (channels == 2)
        format = AL_FORMAT_STEREO16;
    else {
        SDL_free(samples);
        return 0;
    }

    ALuint buffer;

    alGenBuffers(1, &buffer);
    alBufferData(buffer, format, samples, sampleCount * channels * sizeof(short), sampleRate);

    SDL_free(samples);

    if (!_is3D) {
        guiSounds[guiSoundCount].buffer = buffer;
        guiSounds[guiSoundCount].active = TRUE;
        guiSoundSource(buffer);
    }

    return buffer;
}

ALuint guiSoundSource(ALuint _buffer) {
    ALuint source;

    alGenSources(1, &source);
    alSourcei(source, AL_BUFFER, _buffer);

    alSourcei(source, AL_SOURCE_RELATIVE, AL_TRUE);
    alSource3f(source, AL_POSITION, 0, 0, 0);
    alSourcef(source, AL_ROLLOFF_FACTOR, 0);

    guiSounds[guiSoundCount].source = source;
    guiSoundCount++;

    return source;
}

void guiSoundPlay(ALuint _sound, float _volume, bool _loop) {
    if (_sound == 0 || _sound > MAX_GUI_SOUNDS) return;

    guiSound* entry = &guiSounds[_sound - 1];
    if (!entry->active) return;

    alSourcef(entry->source, AL_GAIN, _volume);
    if (_loop) alSourcei(entry->source, AL_LOOPING, AL_TRUE);
    alSourcePlay(entry->source);

    ALint state;
    alGetSourcei(entry->source, AL_SOURCE_STATE, &state);

    SDL_Log("Audio: Source state = %s",
    state == AL_PLAYING ? "PLAYING" :
    state == AL_PAUSED ? "PAUSED" :
    state == AL_STOPPED ? "STOPPED" : "INITIAL");
}

void guiSoundStop(ALuint _sound) {
    guiSound* entry = &guiSounds[_sound - 1];
    if (!entry->active) return;
    alSourceStop(entry->source);
}

void guiSoundFree(ALuint sound) {
    if (sound == 0 || sound > MAX_GUI_SOUNDS) return;

    guiSound* entry = &guiSounds[sound - 1];
    if (!entry->active) return;

    alSourceStop(entry->source);
    alDeleteSources(1, &entry->source);
    alDeleteBuffers(1, &entry->buffer);

    entry->active = false;
}

void guiSoundFreeAll() {
    for (int i = 0; i < MAX_GUI_SOUNDS; i++) {
        if (guiSounds[i].active) guiSoundFree((ALuint)(i + 1)); 
    }
}