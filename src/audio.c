#include "audio.h"

#include <pulse/glib-mainloop.h>
#include <pulse/pulseaudio.h>
#include <string.h>

struct Audio {
    pa_glib_mainloop *loop;
    pa_context *context;
    pa_stream *microphone, *speaker;
    pa_operation *drain;
    GByteArray *input, *output;
    guint offset, notification;
    gboolean recording, playing, prepare, complete;
    AudioEvent event;
    void (*notify)(AudioEvent, gpointer);
    void (*captured)(const GByteArray *, gpointer);
    gpointer data;
};

Audio *audio_new(void (*notify)(AudioEvent, gpointer), void (*captured)(const GByteArray *, gpointer),
                 gpointer data)
{
    Audio *audio = g_new0(Audio, 1);
    audio->notify = notify;
    audio->captured = captured;
    audio->data = data;
    return audio;
}

static void close_stream(pa_stream **stream)
{
    if (!*stream)
        return;
    pa_stream_set_state_callback(*stream, NULL, NULL);
    pa_stream_set_read_callback(*stream, NULL, NULL);
    pa_stream_set_write_callback(*stream, NULL, NULL);
    pa_stream_disconnect(*stream);
    g_clear_pointer(stream, pa_stream_unref);
}

static void close_playback(Audio *audio)
{
    if (audio->drain) {
        pa_operation_cancel(audio->drain);
        g_clear_pointer(&audio->drain, pa_operation_unref);
    }
    close_stream(&audio->speaker);
    g_byte_array_set_size(audio->output, 0);
    audio->offset = 0;
    audio->playing = audio->prepare = FALSE;
}

static gboolean dispatch_event(gpointer data)
{
    Audio *audio = data;
    audio->notification = 0;
    audio->notify(audio->event, audio->data);
    return G_SOURCE_REMOVE;
}

static void notify(Audio *audio, AudioEvent event)
{
    if (!audio->notification) {
        audio->event = event;
        audio->notification = g_idle_add(dispatch_event, audio);
    }
}

static void fail(Audio *audio, gboolean capture)
{
    if (capture) {
        close_stream(&audio->microphone);
        audio->recording = FALSE;
        g_byte_array_set_size(audio->input, 0);
        notify(audio, AUDIO_CAPTURE_ERROR);
    } else {
        if (audio->playing)
            notify(audio, AUDIO_PLAYBACK_ERROR);
        close_playback(audio);
    }
}

static gboolean read_capture(Audio *audio)
{
    pa_stream *stream = audio->microphone;
    if (!stream || pa_stream_get_state(stream) != PA_STREAM_READY)
        return TRUE;

    const guint limit = INPUT_RATE * RECORDING_SECONDS * 2;
    for (;;) {
        const void *samples;
        size_t bytes;
        if (pa_stream_peek(stream, &samples, &bytes) < 0)
            return FALSE;
        if (!bytes)
            return TRUE;
        guint count = MIN(bytes, limit - audio->input->len);
        if (samples) {
            g_byte_array_append(audio->input, samples, count);
        } else {
            guint offset = audio->input->len;
            g_byte_array_set_size(audio->input, offset + count);
            if (count)
                memset(audio->input->data + offset, 0, count);
        }
        if (pa_stream_drop(stream) < 0)
            return FALSE;
    }
}

static void capture_ready(pa_stream *stream, size_t bytes, void *data)
{
    (void)stream;
    (void)bytes;
    Audio *audio = data;
    guint before = audio->input->len;
    if (!read_capture(audio))
        fail(audio, TRUE);
    else if (audio->input->len > before)
        audio->captured(audio->input, audio->data);
}

static void playback_drained(pa_stream *stream, int success, void *data)
{
    (void)stream;
    Audio *audio = data;
    g_clear_pointer(&audio->drain, pa_operation_unref);
    close_playback(audio);
    notify(audio, success ? AUDIO_FINISHED : AUDIO_PLAYBACK_ERROR);
}

static gboolean write_playback(Audio *audio, size_t space)
{
    if (!audio->playing || audio->drain)
        return TRUE;
    if (space == (size_t)-1)
        return FALSE;

    guint count = MIN(space, audio->output->len - audio->offset);
    if (count && pa_stream_write(audio->speaker, audio->output->data + audio->offset,
                                 count, NULL, 0, PA_SEEK_RELATIVE) < 0)
        return FALSE;
    audio->offset += count;
    if (audio->complete && audio->offset == audio->output->len) {
        audio->drain = pa_stream_drain(audio->speaker, playback_drained, audio);
        return audio->drain != NULL;
    }
    return TRUE;
}

static void playback_ready(pa_stream *stream, size_t bytes, void *data)
{
    (void)stream;
    if (!write_playback(data, bytes))
        fail(data, FALSE);
}

static void stream_changed(pa_stream *stream, void *data)
{
    Audio *audio = data;
    if (!PA_STREAM_IS_GOOD(pa_stream_get_state(stream)))
        fail(audio, stream == audio->microphone);
}

static gboolean open_stream(Audio *audio, gboolean capture)
{
    const pa_sample_spec spec = capture
        ? (pa_sample_spec){PA_SAMPLE_S16LE, INPUT_RATE, 1}
        : (pa_sample_spec){PA_SAMPLE_FLOAT32LE, OUTPUT_RATE, 1};
    const uint32_t automatic = (uint32_t)-1;
    pa_buffer_attr attributes = {automatic, automatic, automatic, automatic, automatic};
    pa_stream **stream = capture ? &audio->microphone : &audio->speaker;
    *stream = pa_stream_new(audio->context, capture ? "Microphone" : "Voice", &spec, NULL);
    if (!*stream)
        return FALSE;
    pa_stream_set_state_callback(*stream, stream_changed, audio);
    if (capture) {
        attributes.fragsize = INPUT_RATE * 2 / 50;
        pa_stream_set_read_callback(*stream, capture_ready, audio);
        return pa_stream_connect_record(*stream, NULL, &attributes, PA_STREAM_ADJUST_LATENCY) == 0;
    }
    // The service buffers the first PCM samples before writing to this stream.
    attributes.tlength = OUTPUT_RATE * 4 / 50;
    pa_stream_set_write_callback(*stream, playback_ready, audio);
    return pa_stream_connect_playback(*stream, NULL, &attributes, PA_STREAM_ADJUST_LATENCY,
                                      NULL, NULL) == 0;
}

static void context_changed(pa_context *context, void *data)
{
    Audio *audio = data;
    pa_context_state_t state = pa_context_get_state(context);
    if (state == PA_CONTEXT_READY) {
        if (audio->recording && !open_stream(audio, TRUE))
            fail(audio, TRUE);
        if ((audio->prepare || audio->playing) && !open_stream(audio, FALSE))
            fail(audio, FALSE);
    } else if (!PA_CONTEXT_IS_GOOD(state)) {
        if (audio->recording)
            fail(audio, TRUE);
        if (audio->speaker || audio->playing)
            fail(audio, FALSE);
    }
}

static void close_context(Audio *audio)
{
    if (audio->context) {
        pa_context_set_state_callback(audio->context, NULL, NULL);
        pa_context_disconnect(audio->context);
        g_clear_pointer(&audio->context, pa_context_unref);
    }
}

static gboolean connect_audio(Audio *audio)
{
    if (audio->context && PA_CONTEXT_IS_GOOD(pa_context_get_state(audio->context)))
        return TRUE;
    if (!audio->loop) {
        audio->loop = pa_glib_mainloop_new(NULL);
        if (!audio->loop)
            return FALSE;
        audio->input = g_byte_array_new();
        audio->output = g_byte_array_new();
    }
    close_context(audio);
    audio->context = pa_context_new(pa_glib_mainloop_get_api(audio->loop), "T.A.R.S.");
    if (!audio->context)
        return FALSE;
    pa_context_set_state_callback(audio->context, context_changed, audio);
    if (pa_context_connect(audio->context, NULL, PA_CONTEXT_NOFLAGS, NULL) == 0)
        return TRUE;
    close_context(audio);
    return FALSE;
}

gboolean audio_record(Audio *audio)
{
    if (!connect_audio(audio))
        return FALSE;
    g_byte_array_set_size(audio->input, 0);
    audio->recording = TRUE;
    if (pa_context_get_state(audio->context) != PA_CONTEXT_READY || open_stream(audio, TRUE))
        return TRUE;
    close_stream(&audio->microphone);
    audio->recording = FALSE;
    return FALSE;
}

const GByteArray *audio_recording(Audio *audio)
{
    return audio->input;
}

const GByteArray *audio_stop_recording(Audio *audio)
{
    if (!read_capture(audio))
        g_byte_array_set_size(audio->input, 0);
    close_stream(&audio->microphone);
    audio->recording = FALSE;
    return audio->input;
}

void audio_prepare_playback(Audio *audio)
{
    audio->prepare = TRUE;
    if (!audio->speaker && audio->context &&
        pa_context_get_state(audio->context) == PA_CONTEXT_READY && !open_stream(audio, FALSE))
        fail(audio, FALSE);
}

gboolean audio_play(Audio *audio, const void *pcm, guint size, gboolean complete)
{
    if (!connect_audio(audio))
        return FALSE;
    audio->playing = TRUE;
    if (!audio->speaker && pa_context_get_state(audio->context) == PA_CONTEXT_READY &&
        !open_stream(audio, FALSE)) {
        close_playback(audio);
        return FALSE;
    }
    return audio_append(audio, pcm, size, complete);
}

gboolean audio_append(Audio *audio, const void *pcm, guint size, gboolean complete)
{
    if (!audio->playing)
        return FALSE;
    if (audio->offset) {
        g_byte_array_remove_range(audio->output, 0, audio->offset);
        audio->offset = 0;
    }
    if (size)
        g_byte_array_append(audio->output, pcm, size);
    audio->complete = complete;
    return !audio->speaker || pa_stream_get_state(audio->speaker) != PA_STREAM_READY ||
           write_playback(audio, pa_stream_writable_size(audio->speaker));
}

void audio_cancel(Audio *audio)
{
    g_clear_handle_id(&audio->notification, g_source_remove);
    if (audio->loop) {
        close_stream(&audio->microphone);
        close_playback(audio);
        audio->recording = FALSE;
        g_byte_array_set_size(audio->input, 0);
    }
}

void audio_suspend(Audio *audio)
{
    audio_cancel(audio);
    close_context(audio);
    g_clear_pointer(&audio->loop, pa_glib_mainloop_free);
    g_clear_pointer(&audio->input, g_byte_array_unref);
    g_clear_pointer(&audio->output, g_byte_array_unref);
}

void audio_free(Audio *audio)
{
    audio_suspend(audio);
    g_free(audio);
}
