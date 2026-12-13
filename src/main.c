#include <errno.h>
#include <stdarg.h>
#include "audio.h"
#include "http.h"
#include "model.h"
#include "process.h"
#include "shortcut.h"
#include "speech.h"
#include "status.h"
#include "transcription.h"
#include "tray.h"

#include <fcntl.h>
#include <glib-unix.h>
#include <gio/gunixsocketaddress.h>
#include <json-c/json.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

G_DEFINE_AUTOPTR_CLEANUP_FUNC(json_object, json_object_put)

enum { ENGINE_IDLE_MS = 120000, REQUEST_TIMEOUT_MS = 120000,
       ASR_STEP_BYTES = INPUT_RATE * 2 * 320 / 1000,
       ASR_LOOKAHEAD_BYTES = INPUT_RATE * 2 * 15 / 1000,
       PCM_BYTES_PER_MS = OUTPUT_RATE * 4 / 1000,
       FIRST_SPEECH_LIMIT = 48, MAX_SPEECH_LIMIT = 192,
       ENGINE_SLOTS = 3, SLOT_CONTEXT = 4096, ANSWER_SLOT = 2, ANSWER_TOKENS = 768 };
typedef enum { IDLE, RECORDING, TRANSCRIBING, RESPONDING, PLAYING } Phase;

typedef struct {
    char *question, *answer;
} Exchange;

typedef struct {
    GMainLoop *loop;
    int exit_code;
    char *window_path, *engine_path, *key;
    Process window, menu, engine;
    Tray *tray;
    Shortcut *shortcut;
    char *shortcut_name;
    Model *model;
    Audio *audio;
    SoupSession *network;
    Transcription *transcription;
    Http *request, *answer, *answer_prefill;
    Status status;
    Phase phase;
    gboolean tray_requested, english, request_english, shortcut_recording;
    gboolean engine_failed, restarting, stopping, engine_available, capturing_shortcut;
    gboolean prefill_attempted, first_segment, answer_ended, playing_answer;
    gboolean answer_cached, prefill_english;
    guint recording_timer, idle_timer, startup_timer, timeout;
    int port, progress, next_speech_limit, speech_chars;
    double rate;
    guint prefilled, speech_received, history_skip;
    gint64 speech_start, first_pcm;
    SpeechRange range;
    GString *engine_log, *answer_text, *events, *speech, *transcript;
    GByteArray *pending_pcm, *voice_chunk;
    char *detail, *question;
    GQueue history;
} Assistant;

static void start_engine(Assistant *app);
static void transcribe(Assistant *app);
static void reset(Assistant *app, const char *error);
static void advance_speech(Assistant *app);
static void check_answer_context(Assistant *app);

static void exchange_free(gpointer data)
{
    Exchange *exchange = data;
    g_free(exchange->question);
    g_free(exchange->answer);
    g_free(exchange);
}

static const char *localized(gboolean english, const char *fr, const char *en)
{
    return english ? en : fr;
}

static const char *language_code(gboolean english) { return english ? "en" : "fr"; }

static char *json_quote(const char *text)
{
    g_autoptr(json_object) value = json_object_new_string(text ? text : "");
    return g_strdup(json_object_to_json_string_ext(value, JSON_C_TO_STRING_PLAIN));
}

static const char *json_boolean(gboolean value) { return value ? "true" : "false"; }

static void window_send(Assistant *app, const char *format, ...) G_GNUC_PRINTF(2, 3);

static void window_send(Assistant *app, const char *format, ...)
{
    if (!app->window.child)
        return;
    va_list args;
    va_start(args, format);
    g_autofree char *message = g_strdup_vprintf(format, args);
    va_end(args);
    process_send(&app->window, message);
}

static void publish_status(Assistant *app)
{
    g_autofree char *detail = json_quote(app->detail);
    window_send(app, "{\"status\":%d,\"detail\":%s,\"engine\":%s}\n",
                app->status, detail, json_boolean(app->engine_available));
}

static void status(Assistant *app, Status value, const char *detail, gboolean engine_available)
{
    app->status = value;
    g_free(app->detail);
    app->detail = g_strdup(detail);
    app->engine_available = engine_available;
    publish_status(app);
}

static void publish_exchange(Assistant *app)
{
    const Exchange *exchange = g_queue_peek_tail(&app->history);
    if (!exchange)
        return;
    g_autofree char *question = json_quote(exchange->question);
    g_autofree char *answer = json_quote(exchange->answer);
    window_send(app, "{\"question\":%s,\"answer\":%s}\n", question, answer);
}

static void publish_rate(Assistant *app)
{
    char rate[G_ASCII_DTOSTR_BUF_SIZE];
    window_send(app, "{\"tokensPerSecond\":%s}\n", g_ascii_dtostr(rate, sizeof rate, app->rate));
}

static GKeyFile *read_preferences(void)
{
    // Read the same INI file as the Qt window.
    g_autofree char *path = g_build_filename(g_get_user_config_dir(), "T.A.R.S.", "tars.conf", NULL);
    GKeyFile *preferences = g_key_file_new();
    g_key_file_load_from_file(preferences, path, G_KEY_FILE_NONE, NULL);
    return preferences;
}

static void reload_preferences(Assistant *app)
{
    g_autoptr(GKeyFile) preferences = read_preferences();
    g_autofree char *language = g_key_file_get_string(preferences, "General", "language", NULL);
    app->english = g_strcmp0(language, "en") == 0;
}

static SoupSession *network(Assistant *app)
{
    if (!app->network) {
        g_autoptr(GProxyResolver) direct = g_simple_proxy_resolver_new(NULL, NULL);
        app->network = soup_session_new_with_options("timeout", 120u, "proxy-resolver", direct, NULL);
    }
    return app->network;
}

static void post(Assistant *app, Http **pending, const char *path, const char *body,
                 HttpRead read, HttpDone done)
{
    g_autofree char *url = g_strdup_printf("http://127.0.0.1:%d%s", app->port, path);
    g_autofree char *auth = g_strconcat("Bearer ", app->key, NULL);
    g_autoptr(SoupMessage) message = soup_message_new("POST", url);
    g_autoptr(GBytes) bytes = g_bytes_new(body, strlen(body));
    soup_message_headers_replace(soup_message_get_request_headers(message), "Authorization", auth);
    soup_message_set_request_body_from_bytes(message, "application/json", bytes);
    http_start(pending, network(app), message, read, done, app);
}

static gboolean timed_out(gpointer data)
{
    Assistant *app = data;
    app->timeout = 0;
    reset(app, localized(app->english, "Le modèle ou la sortie audio ne répond plus. Réessayez.",
                         "The model or audio output stopped responding. Try again."));
    return G_SOURCE_REMOVE;
}

static void arm_timeout(Assistant *app)
{
    g_clear_handle_id(&app->timeout, g_source_remove);
    app->timeout = g_timeout_add(REQUEST_TIMEOUT_MS, timed_out, app);
}

static gboolean stop_idle_engine(gpointer data)
{
    Assistant *app = data;
    app->idle_timer = 0;
    http_cancel(&app->answer_prefill);
    audio_suspend(app->audio);
    g_clear_object(&app->network);
    g_string_truncate(app->engine_log, 0);
    app->stopping = TRUE;
    app->port = 0;
    process_kill(&app->engine);
    return G_SOURCE_REMOVE;
}

static void arm_idle(Assistant *app)
{
    g_clear_handle_id(&app->idle_timer, g_source_remove);
    app->idle_timer = g_timeout_add(ENGINE_IDLE_MS, stop_idle_engine, app);
}

static void reset(Assistant *app, const char *error)
{
    app->phase = IDLE;
    g_clear_handle_id(&app->recording_timer, g_source_remove);
    g_clear_handle_id(&app->timeout, g_source_remove);
    transcription_cancel(&app->transcription);
    http_cancel(&app->request);
    http_cancel(&app->answer);
    http_cancel(&app->answer_prefill);
    audio_cancel(app->audio);
    app->playing_answer = app->shortcut_recording = app->answer_ended = FALSE;
    g_clear_pointer(&app->question, g_free);
    g_byte_array_set_size(app->pending_pcm, 0);
    g_byte_array_set_size(app->voice_chunk, 0);
    g_string_truncate(app->speech, 0);
    g_string_truncate(app->answer_text, 0);
    g_string_truncate(app->transcript, 0);
    g_string_truncate(app->events, 0);
    status(app, error ? STATUS_ERROR : STATUS_READY, error, !app->engine_failed);
    if (app->port)
        arm_idle(app);
    else
        audio_suspend(app->audio);
}

static void audio_event(AudioEvent event, gpointer data)
{
    Assistant *app = data;
    if (app->phase == IDLE)
        return;
    if (event == AUDIO_FINISHED) {
        reset(app, NULL);
    } else {
        reset(app, event == AUDIO_CAPTURE_ERROR
            ? localized(app->english, "Impossible d’ouvrir le microphone. Vérifiez vos paramètres audio et réessayez.",
                        "Could not open the microphone. Check your audio settings and try again.")
            : localized(app->english, "Impossible de lire la réponse. Vérifiez la sortie audio et réessayez.",
                        "Could not play the response. Check your audio output and try again."));
    }
}

static void engine_error(Assistant *app, const GError *error)
{
    g_autofree char *detail = g_strconcat(localized(app->english, "Erreur du moteur. ", "Engine error. "),
                                        error->message, NULL);
    reset(app, detail);
}

static char *completion(const char *instruction, const char *input, int tokens, int slot,
                        gboolean stream, const GList *history)
{
    g_autofree char *system = json_quote(instruction);
    GString *body = g_string_new(NULL);
    g_string_append_printf(body, "{\"temperature\":0,\"max_tokens\":%d,\"id_slot\":%d,\"stream\":%s,"
                           "\"timings_per_token\":%s,\"messages\":[{\"role\":\"system\",\"content\":%s}",
                           tokens, slot, json_boolean(stream), json_boolean(stream), system);
    for (const GList *turn = history; turn; turn = turn->next) {
        const Exchange *exchange = turn->data;
        g_autofree char *question = json_quote(exchange->question);
        g_autofree char *answer = json_quote(exchange->answer);
        g_string_append_printf(body, ",{\"role\":\"user\",\"content\":%s}"
                               ",{\"role\":\"assistant\",\"content\":%s}", question, answer);
    }
    g_string_append_printf(body, ",{\"role\":\"user\",\"content\":%s}]}", input);
    return g_string_free(body, FALSE);
}

static const char *answer_instruction(gboolean english)
{
    return localized(english,
        "You are TARS, a local voice assistant. Answer in spoken French. Start with a direct sentence of at most eight words. "
        "Use earlier messages to understand follow-up questions. "
        "Elaborate if useful. Flag important uncertainty and ask for essential details. No Markdown.",
        "You are TARS, a local voice assistant. Answer in spoken English. Start with a direct sentence of at most eight words. "
        "Use earlier messages to understand follow-up questions. "
        "Elaborate if useful. Flag important uncertainty and ask for essential details. No Markdown.");
}

static void answer_prefill_done(const GError *error, gpointer data)
{
    Assistant *app = data;
    app->answer_cached = !error;
}

static void warm_answer(Assistant *app, gboolean english)
{
    if (app->answer_prefill || (app->answer_cached && app->prefill_english == english))
        return;
    app->prefill_english = english;
    app->answer_cached = FALSE;
    g_autofree char *body = completion(answer_instruction(english), "\"?\"", 1, ANSWER_SLOT, FALSE, NULL);
    post(app, &app->answer_prefill, "/v1/chat/completions", body, NULL, answer_prefill_done);
}

static json_object *first_choice(json_object *json)
{
    json_object *choices = json_object_object_get(json, "choices");
    return json_object_is_type(choices, json_type_array) ? json_object_array_get_idx(choices, 0) : NULL;
}

static void accept_transcript(Assistant *app, const char *text);

static gboolean receive_transcript(SoupMessage *message, const guint8 *bytes, gsize size, gpointer data)
{
    (void)message;
    Assistant *app = data;
    g_string_append_len(app->transcript, (const char *)bytes, size);
    return app->transcript->len <= 64 * 1024;
}

static void transcript_done(const GError *error, gpointer data)
{
    Assistant *app = data;
    if (error) {
        engine_error(app, error);
        return;
    }
    g_autoptr(json_object) json = json_tokener_parse(app->transcript->str);
    json_object *message = json_object_object_get(first_choice(json), "message");
    const char *content = json_object_get_string(json_object_object_get(message, "content"));
    g_autofree char *text = content ? g_strdup(content) : NULL;
    accept_transcript(app, text ? g_strstrip(text) : NULL);
}

static void transcribe(Assistant *app)
{
    // The stopped capture remains available until reset.
    const GByteArray *pcm = audio_recording(app->audio);
    guint size = speech_padded_end(&app->range, pcm->len) - app->range.begin;
    g_autofree char *wave = speech_encode_wav(pcm->data + app->range.begin, size);
    g_autofree char *input = g_strdup_printf("[{\"type\":\"input_audio\",\"input_audio\":"
                                             "{\"data\":\"%s\",\"format\":\"wav\"}}]", wave);
    int tokens = CLAMP(32 + size / (INPUT_RATE * 2 / 8), 48, 256);
    const char *instruction = localized(app->request_english, "Perform ASR in French.", "Perform ASR in English.");
    g_autofree char *body = completion(instruction, input, tokens, -1, FALSE, NULL);
    post(app, &app->request, "/v1/chat/completions", body, receive_transcript, transcript_done);
    arm_timeout(app);
}

static void prefill_done(const char *text, gpointer data)
{
    Assistant *app = data;
    if (app->phase == TRANSCRIBING && !app->request) {
        if (text && *text)
            accept_transcript(app, text);
        else
            transcribe(app);
    }
}

static void prefill_recording(const GByteArray *pcm, gpointer data)
{
    Assistant *app = data;
    if (app->phase != RECORDING || !app->port)
        return;
    speech_measure(&app->range, pcm);
    if (!app->range.end)
        return;
    if (!app->prefill_attempted) {
        transcription_start(&app->transcription, network(app), app->port, app->key,
                            language_code(app->request_english), prefill_done, app);
        app->prefill_attempted = TRUE;
    }
    guint until = speech_padded_end(&app->range, pcm->len);
    guint offset = app->range.begin + app->prefilled;
    // The encoder processes 32 mel frames per step with 15 ms of initial lookahead.
    guint next = offset + ASR_STEP_BYTES + (app->prefilled ? 0 : ASR_LOOKAHEAD_BYTES);
    if (until >= next) {
        guint end = until - (until - next) % ASR_STEP_BYTES;
        if (transcription_send(app->transcription, pcm->data + offset, end - offset, FALSE))
            app->prefilled = end - app->range.begin;
    }
}

static void stop_recording(Assistant *app)
{
    g_clear_handle_id(&app->recording_timer, g_source_remove);
    http_cancel(&app->answer_prefill);
    app->shortcut_recording = FALSE;
    const GByteArray *pcm = audio_stop_recording(app->audio);
    speech_measure(&app->range, pcm);
    if (!app->range.end || app->range.end > pcm->len) {
        reset(app, localized(app->english, "Aucune parole détectée. Vérifiez le microphone et réessayez.",
                             "No speech detected. Check your microphone and try again."));
        return;
    }
    if (app->request_english != app->english) {
        transcription_cancel(&app->transcription);
        app->request_english = app->english;
    }
    audio_prepare_playback(app->audio);
    app->phase = TRANSCRIBING;
    status(app, STATUS_TRANSCRIBING, NULL, FALSE);
    if (app->transcription) {
        guint end = speech_padded_end(&app->range, pcm->len);
        guint sent = app->range.begin + app->prefilled;
        transcription_send(app->transcription, pcm->data + sent, end - sent, TRUE);
        arm_timeout(app);
    } else if (app->port) {
        transcribe(app);
    }
}

static gboolean recording_limit(gpointer data)
{
    Assistant *app = data;
    app->recording_timer = 0;
    stop_recording(app);
    return G_SOURCE_REMOVE;
}

static void record(Assistant *app, gboolean from_shortcut)
{
    if (app->phase != IDLE || app->engine_failed || !model_installed(app->model))
        return;
    app->phase = RECORDING;
    if (!audio_record(app->audio)) {
        audio_event(AUDIO_CAPTURE_ERROR, app);
        return;
    }
    g_clear_handle_id(&app->idle_timer, g_source_remove);
    app->shortcut_recording = from_shortcut;
    app->request_english = app->english;
    app->range = (SpeechRange){0};
    app->prefill_attempted = FALSE;
    app->prefilled = 0;
    status(app, STATUS_LISTENING, NULL, FALSE);
    app->recording_timer = g_timeout_add(RECORDING_SECONDS * 1000, recording_limit, app);
    if (app->port)
        warm_answer(app, app->request_english);
    else
        start_engine(app);
}

static void shortcut_event(gboolean pressed, gpointer data)
{
    Assistant *app = data;
    if (pressed) {
        if (app->phase == TRANSCRIBING || app->phase == RESPONDING || app->phase == PLAYING)
            reset(app, NULL);
        else
            record(app, TRUE);
    } else if (app->shortcut_recording) {
        stop_recording(app);
    }
}

static gboolean receive_answer(SoupMessage *message, const guint8 *bytes, gsize size, gpointer data)
{
    (void)message;
    Assistant *app = data;
    if (app->answer_ended)
        return TRUE;
    g_string_append_len(app->events, (const char *)bytes, size);
    double rate = app->rate;
    char *line = app->events->str;
    char *end;
    while ((end = strchr(line, '\n'))) {
        *end = '\0';
        if (g_str_has_prefix(line, "data:")) {
            const char *event = g_strstrip(line + 5);
            if (g_str_equal(event, "[DONE]")) {
                app->answer_ended = TRUE;
                line = end + 1;
                break;
            }
            g_autoptr(json_object) json = json_tokener_parse(event);
            json_object *timings = json_object_object_get(json, "timings");
            double current = json_object_get_double(json_object_object_get(timings, "predicted_per_second"));
            if (current > 0)
                rate = current;
            json_object *delta = json_object_object_get(first_choice(json), "delta");
            const char *text = json_object_get_string(json_object_object_get(delta, "content"));
            if (text) {
                g_string_append(app->answer_text, text);
                g_string_append(app->speech, text);
            }
        }
        line = end + 1;
    }
    g_string_erase(app->events, 0, line - app->events->str);
    if (rate != app->rate) {
        app->rate = rate;
        publish_rate(app);
    }
    if (!app->answer_ended)
        advance_speech(app);
    return app->events->len <= 64 * 1024 && app->answer_text->len <= 256 * 1024;
}

static void answer_done(const GError *error, gpointer data)
{
    Assistant *app = data;
    if (error) {
        engine_error(app, error);
        return;
    }
    char *text = g_strstrip(app->answer_text->str);
    if (!app->answer_ended || !*text) {
        reset(app, localized(app->english, "Le modèle n’a produit aucune réponse complète. Réessayez.",
                             "The model returned no complete answer. Try again."));
        return;
    }
    app->answer_cached = TRUE;
    app->prefill_english = app->request_english;
    for (guint i = 0; i < app->history_skip; ++i)
        exchange_free(g_queue_pop_head(&app->history));
    Exchange *exchange = g_new(Exchange, 1);
    *exchange = (Exchange){g_steal_pointer(&app->question), g_strdup(text)};
    g_queue_push_tail(&app->history, exchange);
    publish_exchange(app);
    g_strstrip(app->speech->str);
    g_string_set_size(app->speech, strlen(app->speech->str));
    advance_speech(app);
}

static char *answer_completion(Assistant *app)
{
    g_autofree char *input = json_quote(app->question);
    return completion(answer_instruction(app->request_english), input, ANSWER_TOKENS, ANSWER_SLOT,
                      TRUE, g_queue_peek_nth_link(&app->history, app->history_skip));
}

static gboolean receive_token_count(SoupMessage *message, const guint8 *bytes, gsize size, gpointer data)
{
    (void)message;
    Assistant *app = data;
    g_string_append_len(app->events, (const char *)bytes, size);
    return app->events->len <= 4096;
}

static void token_count_done(const GError *error, gpointer data)
{
    Assistant *app = data;
    if (error) {
        engine_error(app, error);
        return;
    }
    g_autoptr(json_object) json = json_tokener_parse(app->events->str);
    g_string_truncate(app->events, 0);
    json_object *count = json_object_object_get(json, "input_tokens");
    int64_t tokens = json_object_get_int64(count);
    if (!json_object_is_type(count, json_type_int) || tokens <= 0) {
        reset(app, localized(app->english, "Impossible de mesurer le contexte de la conversation.",
                             "Could not measure the conversation context."));
        return;
    }
    // Leave room for the entire answer and the slot's final position.
    if (tokens >= SLOT_CONTEXT - ANSWER_TOKENS) {
        if (app->history_skip == app->history.length) {
            reset(app, localized(app->english, "La question est trop longue. Essayez de la raccourcir.",
                                 "The question is too long. Try shortening it."));
        } else {
            ++app->history_skip;
            check_answer_context(app);
        }
        return;
    }
    g_autofree char *body = answer_completion(app);
    post(app, &app->answer, "/v1/chat/completions", body, receive_answer, answer_done);
    arm_timeout(app);
}

static void check_answer_context(Assistant *app)
{
    g_autofree char *body = answer_completion(app);
    post(app, &app->answer, "/v1/chat/completions/input_tokens", body,
         receive_token_count, token_count_done);
}

static void accept_transcript(Assistant *app, const char *text)
{
    if (!text || !*text) {
        reset(app, localized(app->english, "Aucune parole reconnue. Réessayez.",
                             "No speech was recognized. Try again."));
        return;
    }
    app->question = g_strdup(text);
    app->phase = RESPONDING;
    app->answer_cached = FALSE;
    app->first_segment = TRUE;
    app->rate = 0;
    publish_rate(app);
    status(app, STATUS_ANSWERING, NULL, FALSE);
    app->history_skip = 0;
    check_answer_context(app);
    arm_timeout(app);
}

static void start_playback(Assistant *app, gboolean allow_short)
{
    gint64 elapsed_ms = app->first_pcm ? (g_get_monotonic_time() - app->first_pcm) / 1000 : 0;
    guint buffered_ms = app->pending_pcm->len / PCM_BYTES_PER_MS;
    gboolean enough = buffered_ms >= 700 || (buffered_ms >= 120 && buffered_ms >= elapsed_ms + 60);
    if (app->playing_answer || !app->pending_pcm->len || (!allow_short && !enough))
        return;
    if (!audio_play(app->audio, app->pending_pcm->data, app->pending_pcm->len, app->phase == PLAYING)) {
        audio_event(AUDIO_PLAYBACK_ERROR, app);
        return;
    }
    app->playing_answer = TRUE;
    status(app, STATUS_SPEAKING, NULL, FALSE);
    g_byte_array_set_size(app->pending_pcm, 0);
}

static gboolean receive_voice(SoupMessage *message, const guint8 *bytes, gsize size, gpointer data)
{
    Assistant *app = data;
    const char *type = soup_message_headers_get_one(soup_message_get_response_headers(message), "Content-Type");
    if (g_strcmp0(type, "audio/pcm;rate=24000;encoding=float;bits=32") != 0)
        return FALSE;
    g_byte_array_append(app->voice_chunk, bytes, size);
    guint aligned = app->voice_chunk->len & ~3u;
    if (!aligned)
        return TRUE;
    if (!app->first_pcm)
        app->first_pcm = g_get_monotonic_time();
    app->speech_received += aligned;
    if (app->speech_received > PCM_BYTES_PER_MS * 60000) {
        reset(app, localized(app->english, "La réponse vocale est trop longue.", "The spoken answer is too long."));
        return FALSE;
    }
    if (app->playing_answer) {
        if (!audio_append(app->audio, app->voice_chunk->data, aligned, FALSE)) {
            audio_event(AUDIO_PLAYBACK_ERROR, app);
            return FALSE;
        }
    } else {
        g_byte_array_append(app->pending_pcm, app->voice_chunk->data, aligned);
        start_playback(app, FALSE);
        if (app->phase == IDLE)
            return FALSE;
    }
    g_byte_array_remove_range(app->voice_chunk, 0, aligned);
    return TRUE;
}

static void voice_done(const GError *error, gpointer data)
{
    Assistant *app = data;
    if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA)) {
        engine_error(app, error);
    } else if (error || !app->speech_received || app->voice_chunk->len) {
        reset(app, localized(app->english, "Le modèle n’a produit aucune réponse vocale. Réessayez.",
                             "The model returned no spoken answer. Try again."));
    } else {
        gint64 elapsed = MAX(1, (g_get_monotonic_time() - app->speech_start) / 1000);
        gint64 playing_ms = app->speech_received / PCM_BYTES_PER_MS;
        gint64 budget = app->speech_chars * MAX(0, playing_ms - 200) / elapsed;
        app->next_speech_limit = CLAMP(budget, 96, MAX_SPEECH_LIMIT);
        if (app->speech->len || app->answer)
            start_playback(app, TRUE);
        if (app->phase != IDLE)
            advance_speech(app);
    }
}

static void advance_speech(Assistant *app)
{
    if (app->request)
        return;
    if (app->speech->len) {
        int limit = app->first_segment ? FIRST_SPEECH_LIMIT : app->next_speech_limit;
        gsize end = speech_boundary(app->speech->str, limit, app->first_segment, !app->answer);
        if (!end)
            return;
        g_autofree char *text = g_strndup(app->speech->str, end);
        g_string_erase(app->speech, 0, end);
        g_strstrip(text);
        g_autofree char *input = json_quote(text);
        g_autofree char *body = g_strdup_printf(
            "{\"input\":%s,\"lang\":\"%s\",\"voice\":\"male\",\"stream\":true,"
            "\"response_format\":\"pcm\",\"n_predict\":768}", input, language_code(app->request_english));
        app->first_segment = FALSE;
        app->speech_chars = g_utf8_strlen(text, -1);
        app->speech_received = 0;
        app->speech_start = g_get_monotonic_time();
        app->first_pcm = 0;
        if (!app->playing_answer)
            status(app, STATUS_SYNTHESIZING, NULL, FALSE);
        post(app, &app->request, "/tts", body, receive_voice, voice_done);
        arm_timeout(app);
    } else if (!app->answer) {
        app->phase = PLAYING;
        arm_timeout(app);
        if (!app->playing_answer)
            start_playback(app, TRUE);
        else if (!audio_append(app->audio, NULL, 0, TRUE))
            audio_event(AUDIO_PLAYBACK_ERROR, app);
    }
}

static void engine_line(char *line, gpointer data)
{
    Assistant *app = data;
    g_string_append(app->engine_log, line);
    g_string_append_c(app->engine_log, '\n');
    if (app->engine_log->len > 16384)
        g_string_erase(app->engine_log, 0, app->engine_log->len - 8192);
    if (app->port || app->stopping)
        return;
    const char listening[] = "listening on http://127.0.0.1:";
    const char *address = strstr(line, listening);
    if (!address)
        return;
    gint64 port = g_ascii_strtoll(address + sizeof listening - 1, NULL, 10);
    if (port <= 0 || port > 65535)
        return;
    app->port = port;
    g_clear_handle_id(&app->startup_timer, g_source_remove);
    if (app->phase == TRANSCRIBING) {
        transcribe(app);
    } else if (app->phase == RECORDING) {
        prefill_recording(audio_recording(app->audio), app);
        warm_answer(app, app->request_english);
    } else if (app->phase == IDLE) {
        if (app->restarting) {
            app->restarting = FALSE;
            status(app, STATUS_READY, NULL, FALSE);
        }
        warm_answer(app, app->english);
        arm_idle(app);
    }
}

static void engine_exited(int code, gpointer data)
{
    (void)code;
    Assistant *app = data;
    g_clear_handle_id(&app->startup_timer, g_source_remove);
    g_clear_handle_id(&app->idle_timer, g_source_remove);
    app->port = 0;
    if (app->stopping) {
        app->stopping = FALSE;
        if (app->phase == RECORDING || app->phase == TRANSCRIBING)
            start_engine(app);
#ifdef __GLIBC__
        else
            malloc_trim(0);
#endif
        return;
    }
    app->restarting = FALSE;
    app->engine_failed = TRUE;
    g_printerr("%s", app->engine_log->str);
    reset(app, localized(app->english, "Le moteur LFM3-Omni-2B s’est arrêté.",
                         "The LFM3-Omni-2B engine stopped."));
}

static gboolean startup_limit(gpointer data)
{
    Assistant *app = data;
    app->startup_timer = 0;
    process_kill(&app->engine);
    return G_SOURCE_REMOVE;
}

static void engine_child_setup(gpointer parent)
{
    if (prctl(PR_SET_PDEATHSIG, SIGKILL) < 0 || getppid() != GPOINTER_TO_INT(parent))
        _exit(1);
}

static void start_engine(Assistant *app)
{
    if (app->engine.child)
        return;
    app->engine_failed = FALSE;
    app->answer_cached = FALSE;
    g_string_truncate(app->engine_log, 0);
    g_autoptr(GSubprocessLauncher) launcher =
        g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDOUT_SILENCE | G_SUBPROCESS_FLAGS_STDERR_PIPE);
    g_subprocess_launcher_set_child_setup(launcher, engine_child_setup, GINT_TO_POINTER(getpid()), NULL);
    g_auto(GStrv) names = g_listenv();
    for (char **name = names; *name; ++name) {
        if (g_str_has_prefix(*name, "LLAMA_") || g_str_equal(*name, "AIP_HTTP_PORT"))
            g_subprocess_launcher_unsetenv(launcher, *name);
    }
    g_subprocess_launcher_setenv(launcher, "LLAMA_API_KEY", app->key, TRUE);
    char context[16], slots[16];
    g_snprintf(context, sizeof context, "%d", ENGINE_SLOTS * SLOT_CONTEXT);
    g_snprintf(slots, sizeof slots, "%d", ENGINE_SLOTS);
    // Keep the text prompt checkpoint in slot 2 while speech uses the other slots.
    // Full SWA keeps the attention history available when restoring a checkpoint.
    const char *args[] = {app->engine_path, "-m", model_weights(app->model),
        "-mm", model_projector(app->model), "--host", "127.0.0.1", "--port", "0",
        "--no-ui", "--no-warmup", "--reasoning", "off", "--temp", "0", "--parallel", slots,
        "--ctx-size", context, "--swa-full", "--fit", "off",
        "--n-gpu-layers", "0", "--no-repack", "--batch-size", "256",
        "--ubatch-size", "256", "--cache-ram", "0", "--threads-http", "3", NULL};
    g_autoptr(GError) error = NULL;
    if (!process_start(&app->engine, launcher, args, &error)) {
        app->restarting = FALSE;
        app->engine_failed = TRUE;
        g_autofree char *detail = g_strconcat(
            localized(app->english, "Impossible de démarrer llama-server. ", "Could not start llama-server. "),
            error->message, NULL);
        reset(app, detail);
        return;
    }
    app->startup_timer = g_timeout_add(REQUEST_TIMEOUT_MS, startup_limit, app);
}

static void download_progress(int percent, gpointer data)
{
    Assistant *app = data;
    app->progress = percent;
    window_send(app, "{\"progress\":%d}\n", percent);
}

static void download_done(const char *error, gpointer data)
{
    status(data, error ? STATUS_DOWNLOAD_FAILED : STATUS_READY, error, FALSE);
}

static void publish_shortcut(Assistant *app)
{
    g_autofree char *name = json_quote(app->shortcut_name);
    window_send(app, "{\"shortcut\":%s,\"shortcutName\":%s}\n",
                json_boolean(app->shortcut != NULL), name);
}

static gboolean change_shortcut(Assistant *app, const char *name)
{
    if (app->shortcut && g_str_equal(name, app->shortcut_name))
        return TRUE;
    Shortcut *replacement = shortcut_grab(name, shortcut_event, app);
    if (!replacement)
        return FALSE;
    if (app->shortcut_recording)
        reset(app, NULL);
    shortcut_free(app->shortcut);
    app->shortcut = replacement;
    g_free(app->shortcut_name);
    app->shortcut_name = g_strdup(name);
    return TRUE;
}

static void resume_shortcut(Assistant *app)
{
    if (!app->capturing_shortcut)
        return;
    app->capturing_shortcut = FALSE;
    app->shortcut = shortcut_grab(app->shortcut_name, shortcut_event, app);
}

static void window_command(char *line, gpointer data)
{
    Assistant *app = data;
    const char *command = g_strstrip(line);
    if (g_str_equal(command, "ready")) {
        publish_shortcut(app);
        window_send(app, "{\"progress\":%d}\n", app->progress);
        publish_rate(app);
        publish_exchange(app);
        publish_status(app);
    } else if (g_str_equal(command, "download") &&
               (app->status == STATUS_SETUP || app->status == STATUS_DOWNLOAD_FAILED)) {
        download_progress(0, app);
        status(app, STATUS_DOWNLOADING, NULL, FALSE);
        model_download(app->model, app->english, download_progress, download_done, app);
    } else if (g_str_equal(command, "cancel-download") && app->status == STATUS_DOWNLOADING) {
        model_cancel(app->model);
        status(app, STATUS_SETUP, NULL, FALSE);
    } else if (g_str_equal(command, "restart") && app->engine_failed) {
        app->restarting = TRUE;
        status(app, STATUS_LOADING, NULL, FALSE);
        start_engine(app);
    } else if (g_str_equal(command, "talk")) {
        if (app->phase == RECORDING)
            stop_recording(app);
        else
            record(app, FALSE);
    } else if (g_str_equal(command, "cancel") && app->phase != IDLE) {
        reset(app, NULL);
    } else if (g_str_equal(command, "capture-shortcut")) {
        if (app->shortcut_recording)
            reset(app, NULL);
        shortcut_free(g_steal_pointer(&app->shortcut));
        app->capturing_shortcut = TRUE;
        window_send(app, "{\"shortcutCaptureReady\":true}\n");
    } else if (g_str_equal(command, "resume-shortcut")) {
        resume_shortcut(app);
        publish_shortcut(app);
    } else if (g_str_has_prefix(command, "shortcut ")) {
        resume_shortcut(app);
        gboolean saved = change_shortcut(app, command + sizeof("shortcut ") - 1);
        publish_shortcut(app);
        window_send(app, "{\"shortcutSaved\":%s}\n", json_boolean(saved));
    } else if (g_str_equal(command, "preferences")) {
        reload_preferences(app);
    }
}

static void window_exited(int code, gpointer data)
{
    Assistant *app = data;
    resume_shortcut(app);
    if (!app->tray) {
        app->exit_code = code == 0 || code == 2 ? 0 : 1;
        g_main_loop_quit(app->loop);
    }
}

static void start_window(Assistant *app, gboolean hidden)
{
    g_autoptr(GSubprocessLauncher) launcher =
        g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE);
    gboolean qt_tray = app->tray_requested && !app->tray;
    const char *args[] = {app->window_path, qt_tray ? "--tray" : NULL,
                          hidden ? "--background" : NULL, NULL};
    g_autoptr(GError) error = NULL;
    if (!process_start(&app->window, launcher, args, &error)) {
        g_printerr("T.A.R.S.: %s\n", error->message);
        app->exit_code = 1;
        g_main_loop_quit(app->loop);
    }
}

static void open_window(gpointer data)
{
    Assistant *app = data;
    if (app->window.child)
        window_send(app, "{\"open\":true}\n");
    else
        start_window(app, FALSE);
    if (!app->exit_code && app->phase == IDLE && !app->port && !app->engine_failed &&
        model_installed(app->model))
        start_engine(app);
}

static void menu_exited(int code, gpointer data)
{
    Assistant *app = data;
    if (code == 1)
        open_window(app);
    else if (code == 2)
        g_main_loop_quit(app->loop);
}

static void open_menu(gpointer data)
{
    Assistant *app = data;
    if (app->menu.child)
        return;
    g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
    const char *args[] = {app->window_path, "--menu", language_code(app->english), NULL};
    process_start(&app->menu, launcher, args, NULL);
}

static gboolean activate_instance(GSocketService *server, GSocketConnection *connection,
                                  GObject *source, gpointer data)
{
    (void)server; (void)connection; (void)source;
    open_window(data);
    return TRUE;
}

static gboolean quit_signal(gpointer data)
{
    g_main_loop_quit(data);
    return G_SOURCE_CONTINUE;
}

static gboolean notify_instance(GSocketAddress *address)
{
    g_autoptr(GSocketClient) client = g_socket_client_new();
    g_socket_client_set_timeout(client, 1);
    g_autoptr(GSocketConnection) connection =
        g_socket_client_connect(client, G_SOCKET_CONNECTABLE(address), NULL, NULL);
    return connection != NULL;
}

static int activate_running(GSocketAddress *address)
{
    // A concurrent first launch may still be binding its socket.
    for (int attempt = 0; attempt < 20; ++attempt) {
        if (notify_instance(address))
            return 0;
        g_usleep(50000);
    }
    g_printerr("T.A.R.S. is already running.\n");
    return 0;
}

static void free_app(Assistant *app)
{
    process_kill(&app->menu);
    process_kill(&app->window);
    process_kill(&app->engine);
    if (app->menu.child)
        g_subprocess_wait(app->menu.child, NULL, NULL);
    if (app->window.child)
        g_subprocess_wait(app->window.child, NULL, NULL);
    if (app->engine.child)
        g_subprocess_wait(app->engine.child, NULL, NULL);
    transcription_cancel(&app->transcription);
    http_cancel(&app->request);
    http_cancel(&app->answer);
    http_cancel(&app->answer_prefill);
    g_clear_object(&app->network);
    audio_free(app->audio);
    shortcut_free(app->shortcut);
    g_free(app->shortcut_name);
    model_free(app->model);
    tray_free(app->tray);
    g_free(app->window_path);
    g_free(app->engine_path);
    g_free(app->key);
    g_free(app->detail);
    g_free(app->question);
    g_queue_clear_full(&app->history, exchange_free);
    g_string_free(app->engine_log, TRUE);
    g_string_free(app->answer_text, TRUE);
    g_string_free(app->events, TRUE);
    g_string_free(app->speech, TRUE);
    g_string_free(app->transcript, TRUE);
    g_byte_array_unref(app->pending_pcm);
    g_byte_array_unref(app->voice_chunk);
}

int main(int argc, char **argv)
{
    g_set_prgname("tars");
    signal(SIGPIPE, SIG_IGN);
    gboolean background = FALSE, tray_requested = FALSE;
    for (int i = 1; i < argc; ++i) {
        if (g_str_equal(argv[i], "--background"))
            background = TRUE;
        else if (g_str_equal(argv[i], "--tray"))
            tray_requested = TRUE;
    }
    const char *runtime = g_get_user_runtime_dir();
    g_autofree char *lock_path = g_build_filename(runtime, "tars-service.lock", NULL);
    g_autofree char *socket_path = g_build_filename(runtime, "tars.sock", NULL);
    g_autoptr(GSocketAddress) address = g_unix_socket_address_new(socket_path);
    // Keep the lock in a stable inode across restarts.
    int lock = open(lock_path, O_CREAT | O_RDONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (lock < 0) {
        g_printerr("Could not lock the T.A.R.S. session.\n");
        return 1;
    }
    if (flock(lock, LOCK_EX | LOCK_NB) < 0) {
        int blocked = errno == EWOULDBLOCK;
        close(lock);
        return blocked ? (background ? 0 : activate_running(address)) : 1;
    }
    if (!background && g_file_test(socket_path, G_FILE_TEST_EXISTS) && notify_instance(address)) {
        close(lock);
        return 0;
    }
    g_autoptr(GSocketService) server = g_socket_service_new();
    unlink(socket_path);
    mode_t previous_mask = umask(0077);
    gboolean listening = g_socket_listener_add_address(G_SOCKET_LISTENER(server), address,
        G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_DEFAULT, NULL, NULL, NULL);
    umask(previous_mask);
    if (!listening) {
        g_printerr("Could not open the T.A.R.S. session.\n");
        close(lock);
        return 1;
    }

    g_autofree char *executable = g_file_read_link("/proc/self/exe", NULL);
    g_autofree char *directory = g_path_get_dirname(executable ? executable : argv[0]);
    g_autofree char *models = g_build_filename(directory, "models", NULL);
    if (g_mkdir_with_parents(models, 0755) < 0) {
        g_printerr("Could not create the models/ directory.\n");
        unlink(socket_path);
        close(lock);
        return 1;
    }

    g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
    Assistant app = {
        .loop = loop, .window_path = g_build_filename(directory, "bin", "tars-window", NULL),
        .engine_path = g_build_filename(directory, "bin", "llama-server", NULL),
        .key = g_uuid_string_random(), .model = model_new(models),
        .engine_log = g_string_new(NULL), .answer_text = g_string_new(NULL),
        .events = g_string_new(NULL), .speech = g_string_new(NULL), .transcript = g_string_new(NULL),
        .pending_pcm = g_byte_array_new(), .voice_chunk = g_byte_array_new(),
        .window = {.line = window_command, .exit = window_exited, .data = &app},
        .engine = {.line = engine_line, .exit = engine_exited, .data = &app},
        .menu = {.exit = menu_exited, .data = &app},
        .next_speech_limit = MAX_SPEECH_LIMIT, .tray_requested = tray_requested || background
    };
    if (app.tray_requested) {
        g_autofree char *icon = g_build_filename(directory, "tray-icon.argb", NULL);
        app.tray = tray_start(icon, open_window, open_menu, &app);
    }
    app.audio = audio_new(audio_event, prefill_recording, &app);
    g_autoptr(GKeyFile) preferences = read_preferences();
    app.shortcut_name = g_key_file_get_string(preferences, "General", "shortcut", NULL);
    if (!app.shortcut_name)
        app.shortcut_name = g_strdup(DEFAULT_SHORTCUT);
    app.shortcut = shortcut_grab(app.shortcut_name, shortcut_event, &app);
    reload_preferences(&app);
    status(&app, model_installed(app.model) ? STATUS_READY : STATUS_SETUP, NULL, FALSE);
    g_signal_connect(server, "incoming", G_CALLBACK(activate_instance), &app);
    guint interrupt = g_unix_signal_add(SIGINT, quit_signal, loop);
    guint terminate = g_unix_signal_add(SIGTERM, quit_signal, loop);
    if (!background) {
        open_window(&app);
    } else if (!app.tray) {
        start_window(&app, background);
    }
    if (!app.exit_code)
        g_main_loop_run(loop);
    g_source_remove(interrupt);
    g_source_remove(terminate);
    free_app(&app);
    g_socket_service_stop(server);
    unlink(socket_path);
    close(lock);
    return app.exit_code;
}
