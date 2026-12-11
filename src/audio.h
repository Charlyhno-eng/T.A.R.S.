#pragma once

#include <glib.h>

enum { INPUT_RATE = 16000, OUTPUT_RATE = 24000, RECORDING_SECONDS = 30 };
typedef struct Audio Audio;
typedef enum { AUDIO_FINISHED, AUDIO_CAPTURE_ERROR, AUDIO_PLAYBACK_ERROR } AudioEvent;

Audio *audio_new(void (*notify)(AudioEvent, gpointer), void (*captured)(const GByteArray *, gpointer),
                 gpointer data);
gboolean audio_record(Audio *audio);
const GByteArray *audio_recording(Audio *audio);
const GByteArray *audio_stop_recording(Audio *audio);
void audio_prepare_playback(Audio *audio);
gboolean audio_play(Audio *audio, const void *pcm, guint size, gboolean complete);
gboolean audio_append(Audio *audio, const void *pcm, guint size, gboolean complete);
void audio_cancel(Audio *audio);
void audio_suspend(Audio *audio);
void audio_free(Audio *audio);
