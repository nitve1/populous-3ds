// The few SDL audio calls used by runtime/dsound.c, implemented in port3ds/sound3ds.c on one DSP channel.
#pragma once
#include <stdint.h>
#define SDLCALL
#define SDL_AUDIO_F32 0
#define SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK 0
typedef struct SDL_AudioStream SDL_AudioStream;
typedef struct { int format, channels, freq; } SDL_AudioSpec;
typedef void (*SDL_AudioStreamCallback)(void *ud, SDL_AudioStream *s, int additional, int total);
SDL_AudioStream *SDL_OpenAudioDeviceStream(int dev, const SDL_AudioSpec *spec, SDL_AudioStreamCallback cb, void *ud);
int SDL_PutAudioStreamData(SDL_AudioStream *s, const void *buf, int len);
int SDL_ResumeAudioStreamDevice(SDL_AudioStream *s);
const char *SDL_GetError(void);
