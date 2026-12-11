#pragma once

#include <glib.h>

typedef struct Model Model;

Model *model_new(const char *directory);
const char *model_weights(const Model *model);
const char *model_projector(const Model *model);
gboolean model_installed(const Model *model);
void model_download(Model *model, gboolean english, void (*progress)(int, gpointer),
                    void (*done)(const char *, gpointer), gpointer data);
void model_cancel(Model *model);
void model_free(Model *model);
