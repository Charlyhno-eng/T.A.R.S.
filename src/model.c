#include "model.h"
#include "http.h"

#include <errno.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <unistd.h>

static const struct {
    const char *name;
    gsize size;
    const char *sha256;
} files[] = {
    {"LFM3-Omni-2B-Q4_K_M.gguf", 1099630080,
     "9f8d30e9d4fd7a9349d586e077988229b3ca0a0e4ad730897563d1eccc9893e2"},
    {"mmproj-LFM3-Omni-2B-Q4_K_M.gguf", 291586720,
     "0a746c0794782a16d4456b230c2a0b5888a2d94a6677211edbed7d7a4177a39a"},
};

static const char origin[] = "https://huggingface.co/LiquidAI/LFM3-Omni-2B-GGUF/resolve/"
                             "d508b88f08a5b4286f2d2805a6a8d69a0ff44c72/";

struct Model {
    char *paths[G_N_ELEMENTS(files)], *temporary;
    SoupSession *session;
    Http *download;
    FILE *output;
    GChecksum *hash;
    gsize size;
    guint index;
    int percent, write_error;
    gboolean english;
    void (*progress)(int, gpointer);
    void (*done)(const char *, gpointer);
    gpointer data;
};

Model *model_new(const char *directory)
{
    Model *model = g_new0(Model, 1);
    for (guint i = 0; i < G_N_ELEMENTS(files); ++i)
        model->paths[i] = g_build_filename(directory, files[i].name, NULL);
    return model;
}

static gboolean present(const Model *model, guint i)
{
    GStatBuf file;
    return g_stat(model->paths[i], &file) == 0 && S_ISREG(file.st_mode) &&
           (guint64)file.st_size == files[i].size;
}

const char *model_weights(const Model *model) { return model->paths[0]; }
const char *model_projector(const Model *model) { return model->paths[1]; }
gboolean model_installed(const Model *model) { return present(model, 0) && present(model, 1); }

static void clear_file(Model *model)
{
    if (model->output) {
        fclose(model->output);
        model->output = NULL;
    }
    if (model->temporary) {
        g_unlink(model->temporary);
        g_clear_pointer(&model->temporary, g_free);
    }
    g_clear_pointer(&model->hash, g_checksum_free);
}

void model_cancel(Model *model)
{
    http_cancel(&model->download);
    clear_file(model);
    g_clear_object(&model->session);
}

void model_free(Model *model)
{
    model_cancel(model);
    for (guint i = 0; i < G_N_ELEMENTS(files); ++i)
        g_free(model->paths[i]);
    g_free(model);
}

static void finish(Model *model, const char *error)
{
    model_cancel(model);
    model->done(error, model->data);
}

static gboolean write_file(SoupMessage *message, const guint8 *bytes, gsize length, gpointer data)
{
    (void)message;
    Model *model = data;
    if (length > files[model->index].size - model->size)
        return FALSE;
    if (fwrite(bytes, 1, length, model->output) != length) {
        model->write_error = errno;
        return FALSE;
    }
    g_checksum_update(model->hash, bytes, length);
    model->size += length;
    const guint64 previous = model->index ? files[0].size : 0;
    int percent = (previous + model->size) * 100 / (files[0].size + files[1].size);
    if (percent != model->percent) {
        model->percent = percent;
        model->progress(percent, model->data);
    }
    return TRUE;
}

static void download_next(Model *model);

static void downloaded(const GError *error, gpointer data)
{
    Model *model = data;
    guint i = model->index;
    if (model->write_error) {
        finish(model, g_strerror(model->write_error));
    } else if (error && !g_error_matches(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA)) {
        finish(model, error->message);
    } else if (error || model->size != files[i].size ||
               strcmp(g_checksum_get_string(model->hash), files[i].sha256) != 0) {
        finish(model, model->english ? "The downloaded file does not match the official model."
                                     : "Le fichier reçu ne correspond pas au modèle officiel.");
    } else {
        int result = fclose(model->output);
        model->output = NULL;
        if (result || g_rename(model->temporary, model->paths[i]) < 0) {
            finish(model, g_strerror(errno));
            return;
        }
        g_clear_pointer(&model->temporary, g_free);
        clear_file(model);
        ++model->index;
        download_next(model);
    }
}

static void download_next(Model *model)
{
    while (model->index < G_N_ELEMENTS(files) && present(model, model->index))
        ++model->index;
    if (model->index == G_N_ELEMENTS(files)) {
        finish(model, NULL);
        return;
    }
    model->temporary = g_strconcat(model->paths[model->index], ".XXXXXX", NULL);
    int fd = g_mkstemp(model->temporary);
    if (fd < 0) {
        g_clear_pointer(&model->temporary, g_free);
        finish(model, g_strerror(errno));
        return;
    }
    model->output = fdopen(fd, "wb");
    if (!model->output) {
        int saved = errno;
        close(fd);
        finish(model, g_strerror(saved));
        return;
    }
    model->hash = g_checksum_new(G_CHECKSUM_SHA256);
    model->size = 0;
    model->write_error = 0;
    g_autofree char *url = g_strconcat(origin, files[model->index].name, "?download=true", NULL);
    g_autoptr(SoupMessage) message = soup_message_new("GET", url);
    http_start(&model->download, model->session, message, write_file, downloaded, model);
}

void model_download(Model *model, gboolean english, void (*progress)(int, gpointer),
                    void (*done)(const char *, gpointer), gpointer data)
{
    model->session = soup_session_new_with_options("timeout", 30u, NULL);
    model->english = english;
    model->progress = progress;
    model->done = done;
    model->data = data;
    model->index = 0;
    model->percent = -1;
    download_next(model);
}
