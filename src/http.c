#include "http.h"

struct Http {
    Http **pending;
    GCancellable *cancel;
    SoupMessage *message;
    GInputStream *stream;
    HttpRead read;
    HttpDone done;
    gpointer data;
};

static void finish(Http *http, GError *error)
{
    if (http->pending) {
        *http->pending = NULL;
        if (http->done)
            http->done(error, http->data);
    }
    g_clear_error(&error);
    g_clear_object(&http->stream);
    g_object_unref(http->message);
    g_object_unref(http->cancel);
    g_free(http);
}

static void read_next(Http *http);

static void read_ready(GObject *stream, GAsyncResult *result, gpointer data)
{
    Http *http = data;
    GError *error = NULL;
    g_autoptr(GBytes) bytes = g_input_stream_read_bytes_finish(G_INPUT_STREAM(stream), result, &error);
    if (http->pending && bytes && g_bytes_get_size(bytes)) {
        gsize size;
        const guint8 *buffer = g_bytes_get_data(bytes, &size);
        if ((!http->read || http->read(http->message, buffer, size, http->data)) && http->pending) {
            read_next(http);
            return;
        }
        error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_INVALID_DATA, "Flux HTTP invalide");
    }
    finish(http, error);
}

static void read_next(Http *http)
{
    g_input_stream_read_bytes_async(http->stream, 64 * 1024, G_PRIORITY_DEFAULT,
                                    http->cancel, read_ready, http);
}

static void connected(GObject *session, GAsyncResult *result, gpointer data)
{
    Http *http = data;
    GError *error = NULL;
    http->stream = soup_session_send_finish(SOUP_SESSION(session), result, &error);
    if (!http->pending || !http->stream) {
        finish(http, error);
        return;
    }
    guint status = soup_message_get_status(http->message);
    if (!SOUP_STATUS_IS_SUCCESSFUL(status)) {
        finish(http, g_error_new(G_IO_ERROR, G_IO_ERROR_FAILED, "HTTP %u", status));
        return;
    }
    read_next(http);
}

void http_start(Http **pending, SoupSession *session, SoupMessage *message,
                HttpRead read, HttpDone done, gpointer data)
{
    Http *http = g_new0(Http, 1);
    *pending = http;
    http->pending = pending;
    http->cancel = g_cancellable_new();
    http->message = g_object_ref(message);
    http->read = read;
    http->done = done;
    http->data = data;
    soup_session_send_async(session, message, G_PRIORITY_DEFAULT, http->cancel, connected, http);
}

void http_cancel(Http **pending)
{
    if (*pending) {
        Http *http = g_steal_pointer(pending);
        http->pending = NULL;
        g_cancellable_cancel(http->cancel);
    }
}
