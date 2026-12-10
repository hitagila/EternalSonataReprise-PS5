/*
  Simple DirectMedia Layer
  Copyright (C) 1997-2025 Sam Lantinga <slouken@libsdl.org>

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the authors be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.
*/
#include "SDL_internal.h"

#ifdef SDL_AUDIO_DRIVER_PS5

/* PS5 playback through sceAudioOut (libSceAudioOut, loaded for every title),
 * after the Vita driver. The main port takes 48 kHz only, in blocks of 256 to
 * 2048 frames in steps of 256. sceAudioOutOutput blocks until the block
 * before is played, so two buffers alternate and WaitDevice has nothing to
 * wait for. Playback is stereo float; SDL converts and downmixes to it. */

#include "../SDL_sysaudio.h"

#define PS5AUDIO_NUM_BUFFERS 2

#define SCE_USER_SERVICE_USER_ID_SYSTEM      0xFF
#define SCE_AUDIO_OUT_PORT_TYPE_MAIN         0
#define SCE_AUDIO_OUT_PARAM_FORMAT_FLOAT_STEREO 4

extern int sceAudioOutInit(void);
extern int sceAudioOutOpen(int user_id, int type, int index, unsigned int len, unsigned int freq,
                           unsigned int param);
extern int sceAudioOutOutput(int handle, const void *ptr);
extern int sceAudioOutClose(int handle);

struct SDL_PrivateAudioData
{
    int handle;
    Uint8 *rawbuf;
    Uint8 *mixbufs[PS5AUDIO_NUM_BUFFERS];
    int next_buffer;
};

static bool PS5AUDIO_OpenDevice(SDL_AudioDevice *device)
{
    if (device->recording) {
        return SDL_SetError("PS5 audio recording is not supported");
    }

    device->hidden = (struct SDL_PrivateAudioData *)SDL_calloc(1, sizeof(*device->hidden));
    if (!device->hidden) {
        return false;
    }
    device->hidden->handle = -1;

    device->spec.format = SDL_AUDIO_F32LE;
    device->spec.channels = 2;
    device->spec.freq = 48000;
    int frames = ((device->sample_frames + 255) / 256) * 256;
    if (frames < 256) {
        frames = 256;
    } else if (frames > 2048) {
        frames = 2048;
    }
    device->sample_frames = frames;
    SDL_UpdatedAudioDeviceFormat(device);

    const int mixlen = device->buffer_size * PS5AUDIO_NUM_BUFFERS;
    device->hidden->rawbuf = (Uint8 *)SDL_aligned_alloc(64, mixlen);
    if (!device->hidden->rawbuf) {
        return SDL_SetError("Couldn't allocate mixing buffer");
    }
    SDL_memset(device->hidden->rawbuf, 0, mixlen);
    for (int i = 0; i < PS5AUDIO_NUM_BUFFERS; i++) {
        device->hidden->mixbufs[i] = &device->hidden->rawbuf[i * device->buffer_size];
    }

    const int handle = sceAudioOutOpen(SCE_USER_SERVICE_USER_ID_SYSTEM, SCE_AUDIO_OUT_PORT_TYPE_MAIN,
                                       0, (unsigned int)frames, 48000,
                                       SCE_AUDIO_OUT_PARAM_FORMAT_FLOAT_STEREO);
    if (handle < 0) {
        return SDL_SetError("sceAudioOutOpen failed: 0x%x", (unsigned int)handle);
    }
    device->hidden->handle = handle;
    device->hidden->next_buffer = 0;
    return true;
}

static bool PS5AUDIO_PlayDevice(SDL_AudioDevice *device, const Uint8 *buffer, int buffer_size)
{
    (void)buffer_size;
    return sceAudioOutOutput(device->hidden->handle, buffer) >= 0;
}

static bool PS5AUDIO_WaitDevice(SDL_AudioDevice *device)
{
    (void)device;  // PlayDevice blocks until the device takes the next block
    return true;
}

static Uint8 *PS5AUDIO_GetDeviceBuf(SDL_AudioDevice *device, int *buffer_size)
{
    (void)buffer_size;
    Uint8 *result = device->hidden->mixbufs[device->hidden->next_buffer];
    device->hidden->next_buffer = (device->hidden->next_buffer + 1) % PS5AUDIO_NUM_BUFFERS;
    return result;
}

static void PS5AUDIO_CloseDevice(SDL_AudioDevice *device)
{
    if (device->hidden) {
        if (device->hidden->handle >= 0) {
            sceAudioOutOutput(device->hidden->handle, NULL);  // drain
            sceAudioOutClose(device->hidden->handle);
            device->hidden->handle = -1;
        }
        if (device->hidden->rawbuf) {
            SDL_aligned_free(device->hidden->rawbuf);
            device->hidden->rawbuf = NULL;
        }
        SDL_free(device->hidden);
        device->hidden = NULL;
    }
}

static bool PS5AUDIO_Init(SDL_AudioDriverImpl *impl)
{
    const int result = sceAudioOutInit();
    // 0x8026000E: already initialised, by the system or another user of it.
    if (result < 0 && (unsigned int)result != 0x8026000Eu) {
        return SDL_SetError("sceAudioOutInit failed: 0x%x", (unsigned int)result);
    }

    impl->OpenDevice = PS5AUDIO_OpenDevice;
    impl->PlayDevice = PS5AUDIO_PlayDevice;
    impl->WaitDevice = PS5AUDIO_WaitDevice;
    impl->GetDeviceBuf = PS5AUDIO_GetDeviceBuf;
    impl->CloseDevice = PS5AUDIO_CloseDevice;
    impl->OnlyHasDefaultPlaybackDevice = true;
    return true;
}

AudioBootStrap PS5AUDIO_bootstrap = {
    "ps5", "PS5 sceAudioOut", PS5AUDIO_Init, false, false
};

#endif // SDL_AUDIO_DRIVER_PS5
