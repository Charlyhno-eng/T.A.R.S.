#include "transcription.h"

#include <json-c/json.h>

struct Transcription {
    Transcription **pending;
    GCancellable *cancel;
    SoupWebsocketConnection *socket;
    GByteArray *audio;
    const char *language;
    void (*done)(const char *, gpointer);
    gpointer data;
    guint timeout;
    gboolean final;
};

static void finish(Transcription *stream, const char *text)
{
    Transcription **pending = stream->pending;
    if (pending)
        *pending = NULL;
    g_clear_handle_id(&stream->timeout, g_source_remove);
    if (stream->socket) {
        g_signal_handlers_disconnect_by_data(stream->socket, stream);
        if (soup_websocket_connection_get_state(stream->socket) == SOUP_WEBSOCKET_STATE_OPEN)
            soup_websocket_connection_close(stream->socket, SOUP_WEBSOCKET_CLOSE_NORMAL, NULL);
        g_object_unref(stream->socket);
    }
    g_object_unref(stream->cancel);
    g_byte_array_unref(stream->audio);
    if (pending)
        stream->done(text, stream->data);
    g_free(stream);
}

static gboolean expired(gpointer data)
{
    Transcription *stream = data;
    stream->timeout = 0;
    finish(stream, NULL);
    return G_SOURCE_REMOVE;
}

static void arm_timeout(Transcription *stream, guint ms)
{
    g_clear_handle_id(&stream->timeout, g_source_remove);
    stream->timeout = g_timeout_add(ms, expired, stream);
}

static void flush_audio(Transcription *stream)
{
    if (stream->audio->len) {
        g_autofree char *encoded = g_base64_encode(stream->audio->data, stream->audio->len);
        g_autofree char *message = g_strdup_printf(
            "{\"type\":\"input_audio_buffer.append\",\"audio\":\"%s\"}", encoded);
        soup_websocket_connection_send_text(stream->socket, message);
        g_byte_array_set_size(stream->audio, 0);
    }
    if (stream->final) {
        soup_websocket_connection_send_text(stream->socket,
            "{\"type\":\"input_audio_buffer.commit\",\"final\":true}");
        arm_timeout(stream, 5000);
    }
}

static void closed(SoupWebsocketConnection *socket, gpointer data)
{
    (void)socket;
    finish(data, NULL);
}

static void received(SoupWebsocketConnection *socket, gint format, GBytes *bytes, gpointer data)
{
    (void)socket;
    Transcription *stream = data;
    if (format != SOUP_WEBSOCKET_DATA_TEXT)
        return;
    gsize size;
    const char *payload = g_bytes_get_data(bytes, &size);
    g_autofree char *message = g_strndup(payload, size);
    struct json_object *json = json_tokener_parse(message);
    const char *type = json_object_get_string(json_object_object_get(json, "type"));
    if (g_strcmp0(type, "conversation.item.input_audio_transcription.completed") == 0) {
        const char *transcript = json_object_get_string(json_object_object_get(json, "transcript"));
        g_autofree char *text = transcript ? g_strdup(transcript) : NULL;
        finish(stream, text ? g_strstrip(text) : NULL);
    } else if (g_strcmp0(type, "conversation.item.input_audio_transcription.delta") == 0 && stream->final) {
        arm_timeout(stream, 5000);
    } else if (g_strcmp0(type, "error") == 0) {
        finish(stream, NULL);
    }
    json_object_put(json);
}

static void connected(GObject *session, GAsyncResult *result, gpointer data)
{
    Transcription *stream = data;
    stream->socket = soup_session_websocket_connect_finish(SOUP_SESSION(session), result, NULL);
    if (!stream->socket || !stream->pending) {
        finish(stream, NULL);
        return;
    }
    g_clear_handle_id(&stream->timeout, g_source_remove);
    g_signal_connect(stream->socket, "closed", G_CALLBACK(closed), stream);
    g_signal_connect(stream->socket, "message", G_CALLBACK(received), stream);
    soup_websocket_connection_set_keepalive_interval(stream->socket, 0);
    g_autofree char *update = g_strdup_printf(
        "{\"type\":\"session.update\",\"session\":{\"type\":\"transcription\","
        "\"max_output_tokens\":256,\"audio\":{\"input\":{\"transcription\":{\"language\":\"%s\"}}}}}",
        stream->language);
    soup_websocket_connection_send_text(stream->socket, update);
    flush_audio(stream);
}

static gboolean cancel_handshake(gpointer data)
{
    Transcription *stream = data;
    stream->timeout = 0;
    g_cancellable_cancel(stream->cancel);
    return G_SOURCE_REMOVE;
}

void transcription_start(Transcription **pending, SoupSession *session, int port, const char *key,
                         const char *language, void (*done)(const char *, gpointer), gpointer data)
{
    Transcription *stream = g_new0(Transcription, 1);
    *pending = stream;
    stream->pending = pending;
    stream->cancel = g_cancellable_new();
    stream->audio = g_byte_array_new();
    stream->language = language;
    stream->done = done;
    stream->data = data;
    g_autofree char *url = g_strdup_printf("ws://127.0.0.1:%d/v1/realtime?intent=transcription", port);
    g_autofree char *auth = g_strconcat("Bearer ", key, NULL);
    g_autoptr(SoupMessage) message = soup_message_new("GET", url);
    soup_message_headers_replace(soup_message_get_request_headers(message), "Authorization", auth);
    stream->timeout = g_timeout_add(1000, cancel_handshake, stream);
    soup_session_websocket_connect_async(session, message, NULL, NULL, G_PRIORITY_DEFAULT,
                                         stream->cancel, connected, stream);
}

gboolean transcription_send(Transcription *stream, const guint8 *pcm, guint size, gboolean final)
{
    if (!stream)
        return FALSE;
    if (size)
        g_byte_array_append(stream->audio, pcm, size);
    stream->final = final;
    if (stream->socket)
        flush_audio(stream);
    return TRUE;
}

void transcription_cancel(Transcription **pending)
{
    if (*pending) {
        Transcription *stream = g_steal_pointer(pending);
        stream->pending = NULL;
        if (stream->socket)
            finish(stream, NULL);
        else
            g_cancellable_cancel(stream->cancel);
    }
}
