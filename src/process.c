#include "process.h"

static void read_line(Process *process);

static void read_ready(GObject *source, GAsyncResult *result, gpointer data)
{
    Process *process = data;
    g_autofree char *line = g_data_input_stream_read_line_finish(G_DATA_INPUT_STREAM(source),
                                                                 result, NULL, NULL);
    if (line && G_OBJECT(process->output) == source) {
        process->line(line, process->data);
        read_line(process);
    }
}

static void read_line(Process *process)
{
    g_data_input_stream_read_line_async(process->output, G_PRIORITY_DEFAULT, NULL, read_ready, process);
}

static void send_pending(Process *process);

typedef struct {
    Process *process;
    GBytes *bytes;
} Write;

static void sent(GObject *source, GAsyncResult *result, gpointer data)
{
    Write *write = data;
    Process *process = write->process;
    gboolean ok = g_output_stream_write_all_finish(G_OUTPUT_STREAM(source), result, NULL, NULL);
    g_bytes_unref(write->bytes);
    g_free(write);
    if (process->child && source == G_OBJECT(g_subprocess_get_stdin_pipe(process->child))) {
        process->writing = FALSE;
        if (ok)
            send_pending(process);
        else {
            g_string_free(process->input, TRUE);
            process->input = NULL;
        }
    }
}

static void send_pending(Process *process)
{
    if (!process->input->len)
        return;
    Write *write = g_new(Write, 1);
    write->process = process;
    write->bytes = g_string_free_to_bytes(process->input);
    process->input = g_string_new(NULL);
    GOutputStream *pipe = g_subprocess_get_stdin_pipe(process->child);
    gsize size;
    const void *bytes = g_bytes_get_data(write->bytes, &size);
    process->writing = TRUE;
    g_output_stream_write_all_async(pipe, bytes, size, G_PRIORITY_DEFAULT, NULL, sent, write);
}

void process_send(Process *process, const char *text)
{
    if (!process->input)
        return;
    g_string_append(process->input, text);
    if (!process->writing)
        send_pending(process);
}

static void exited(GObject *source, GAsyncResult *result, gpointer data)
{
    Process *process = data;
    GSubprocess *child = G_SUBPROCESS(source);
    gboolean waited = g_subprocess_wait_finish(child, result, NULL);
    int status = waited && g_subprocess_get_if_exited(child) ? g_subprocess_get_exit_status(child) : -1;
    g_clear_object(&process->output);
    if (process->input) {
        g_string_free(process->input, TRUE);
        process->input = NULL;
    }
    process->writing = FALSE;
    g_clear_object(&process->child);
    process->exit(status, process->data);
}

gboolean process_start(Process *process, GSubprocessLauncher *launcher, const char *const *argv,
                       GError **error)
{
    process->child = g_subprocess_launcher_spawnv(launcher, argv, error);
    if (!process->child)
        return FALSE;
    GInputStream *pipe = g_subprocess_get_stdout_pipe(process->child);
    if (!pipe)
        pipe = g_subprocess_get_stderr_pipe(process->child);
    if (pipe) {
        process->output = g_data_input_stream_new(pipe);
        read_line(process);
    }
    if (g_subprocess_get_stdin_pipe(process->child))
        process->input = g_string_new(NULL);
    g_subprocess_wait_async(process->child, NULL, exited, process);
    return TRUE;
}

void process_kill(Process *process)
{
    if (process->child)
        g_subprocess_force_exit(process->child);
}
