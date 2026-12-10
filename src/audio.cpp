#include "audio.h"

#include <QMetaObject>

#include <pulse/pulseaudio.h>

#include <algorithm>
#include <cstdint>
#include <utility>

namespace {
constexpr int maxRecordingBytes = Audio::inputRate * Audio::recordingSeconds * 2;
constexpr uint32_t automatic = uint32_t(-1);

struct PulseLock {
    explicit PulseLock(pa_threaded_mainloop *loop) : loop(loop) { pa_threaded_mainloop_lock(loop); }
    ~PulseLock() { pa_threaded_mainloop_unlock(loop); }
    pa_threaded_mainloop *loop;
};

void closeStream(pa_stream *&stream)
{
    if (stream) {
        pa_stream_set_state_callback(stream, nullptr, nullptr);
        pa_stream_set_read_callback(stream, nullptr, nullptr);
        pa_stream_set_write_callback(stream, nullptr, nullptr);
        pa_stream_disconnect(stream);
        pa_stream_unref(std::exchange(stream, nullptr));
    }
}
}

struct Audio::Connection {
    explicit Connection(Audio &owner) : owner(owner) {}

    ~Connection()
    {
        if (loop) {
            pa_threaded_mainloop_stop(loop);
            clear();
            closeContext();
            pa_threaded_mainloop_free(loop);
        }
    }

    bool initialize()
    {
        if (loop) {
            return true;
        }
        loop = pa_threaded_mainloop_new();
        if (!loop || pa_threaded_mainloop_start(loop) < 0) {
            if (loop) {
                pa_threaded_mainloop_free(std::exchange(loop, nullptr));
            }
            return false;
        }
        return true;
    }

    bool connectContext()
    {
        if (context && PA_CONTEXT_IS_GOOD(pa_context_get_state(context))) {
            return true;
        }
        closeContext();
        context = pa_context_new(pa_threaded_mainloop_get_api(loop), "T.A.R.S.");
        if (!context) {
            return false;
        }
        pa_context_set_state_callback(context, [](pa_context *context, void *data) {
            auto &self = *static_cast<Connection *>(data);
            const auto state = pa_context_get_state(context);
            if (state == PA_CONTEXT_READY) {
                if (self.recording && !self.openStream(true)) {
                    self.fail(true);
                }
                if (self.playing && !self.openStream(false)) {
                    self.fail(false);
                }
            } else if (!PA_CONTEXT_IS_GOOD(state)) {
                if (self.recording) {
                    self.fail(true);
                }
                if (self.speaker || self.playing) {
                    self.fail(false);
                }
            }
        }, this);
        if (pa_context_connect(context, nullptr, PA_CONTEXT_NOFLAGS, nullptr) < 0) {
            closeContext();
            return false;
        }
        return true;
    }

    void closeContext()
    {
        if (context) {
            pa_context_set_state_callback(context, nullptr, nullptr);
            pa_context_disconnect(context);
            pa_context_unref(std::exchange(context, nullptr));
        }
    }

    bool openStream(bool capture)
    {
        const pa_sample_spec spec = capture
            ? pa_sample_spec{PA_SAMPLE_S16LE, inputRate, 1}
            : pa_sample_spec{PA_SAMPLE_FLOAT32LE, outputRate, 1};
        auto *&stream = capture ? microphone : speaker;
        stream = pa_stream_new(context, capture ? "Microphone" : "Voice", &spec, nullptr);
        if (!stream) {
            return false;
        }
        pa_stream_set_state_callback(stream, [](pa_stream *stream, void *data) {
            auto &self = *static_cast<Connection *>(data);
            if (!PA_STREAM_IS_GOOD(pa_stream_get_state(stream))) {
                self.fail(stream == self.microphone);
            }
        }, this);
        if (capture) {
            pa_stream_set_read_callback(stream, [](pa_stream *, size_t, void *data) {
                auto &self = *static_cast<Connection *>(data);
                if (!self.read()) {
                    self.fail(true);
                }
            }, this);
            const pa_buffer_attr attributes{automatic, automatic, automatic, automatic, inputRate * 2 / 50};
            return pa_stream_connect_record(stream, nullptr, &attributes, PA_STREAM_ADJUST_LATENCY) == 0;
        }
        pa_stream_set_write_callback(stream, [](pa_stream *, size_t bytes, void *data) {
            auto &self = *static_cast<Connection *>(data);
            if (!self.write(bytes)) {
                self.fail(false);
            }
        }, this);
        const pa_buffer_attr attributes{automatic, outputRate * 4 / 20, automatic, automatic, automatic};
        return pa_stream_connect_playback(stream, nullptr, &attributes, PA_STREAM_ADJUST_LATENCY,
                                          nullptr, nullptr) == 0;
    }

    bool read()
    {
        if (!microphone || pa_stream_get_state(microphone) != PA_STREAM_READY) {
            return true;
        }
        for (;;) {
            const size_t available = pa_stream_readable_size(microphone);
            if (available == size_t(-1)) {
                return false;
            }
            if (!available) {
                return true;
            }
            const void *samples = nullptr;
            size_t bytes = 0;
            if (pa_stream_peek(microphone, &samples, &bytes) < 0) {
                return false;
            }
            if (!bytes) {
                return true;
            }
            const auto count = std::min(qsizetype(bytes), maxRecordingBytes - input.size());
            if (samples) {
                input.append(static_cast<const char *>(samples), count);
            } else {
                input.resize(input.size() + count, '\0');
            }
            if (pa_stream_drop(microphone) < 0) {
                return false;
            }
        }
    }

    bool write(size_t bytes)
    {
        if (!playing || drain) {
            return true;
        }
        const auto count = std::min(qsizetype(bytes), output.size() - offset);
        if (count && pa_stream_write(speaker, output.constData() + offset, count, nullptr, 0,
                                     PA_SEEK_RELATIVE) < 0) {
            return false;
        }
        offset += count;
        if (complete && offset == output.size()) {
            drain = pa_stream_drain(speaker, [](pa_stream *, int success, void *data) {
                auto &self = *static_cast<Connection *>(data);
                pa_operation_unref(std::exchange(self.drain, nullptr));
                self.finishPlayback(success);
            }, this);
            return drain != nullptr;
        }
        return true;
    }

    void closePlayback()
    {
        if (drain) {
            pa_operation_cancel(drain);
            pa_operation_unref(std::exchange(drain, nullptr));
        }
        closeStream(speaker);
        output.clear();
        offset = 0;
        playing = false;
    }

    void clear()
    {
        ++generation;
        closeStream(microphone);
        closePlayback();
        recording = false;
        input.clear();
    }

    void fail(bool capture)
    {
        if (!capture) {
            if (playing) {
                finishPlayback(false);
            } else {
                closePlayback();
            }
            return;
        }
        closeStream(microphone);
        recording = false;
        input.clear();
        notify([this] { owner.failed(true); });
    }

    void finishPlayback(bool success)
    {
        closePlayback();
        notify([this, success] {
            if (success) {
                owner.playbackFinished();
            } else {
                owner.failed(false);
            }
        });
    }

    template<class Callback>
    void notify(Callback callback)
    {
        const auto ticket = generation;
        QMetaObject::invokeMethod(&notifications, [this, ticket, callback] {
            {
                PulseLock lock(loop);
                if (ticket != generation) {
                    return;
                }
            }
            callback();
        }, Qt::QueuedConnection);
    }

    Audio &owner;
    QObject notifications;
    pa_threaded_mainloop *loop = nullptr;
    pa_context *context = nullptr;
    pa_stream *microphone = nullptr;
    pa_stream *speaker = nullptr;
    pa_operation *drain = nullptr;
    QByteArray input, output;
    qsizetype offset = 0;
    uint64_t generation = 0;
    bool recording = false;
    bool playing = false;
    bool complete = false;
};

Audio::Audio() : connection_(std::make_unique<Connection>(*this)) {}
Audio::~Audio() = default;

bool Audio::record()
{
    auto &c = *connection_;
    if (!c.initialize()) {
        return false;
    }
    PulseLock lock(c.loop);
    ++c.generation;
    if (!c.connectContext()) {
        return false;
    }
    c.recording = true;
    if (pa_context_get_state(c.context) == PA_CONTEXT_READY && !c.openStream(true)) {
        closeStream(c.microphone);
        c.recording = false;
        return false;
    }
    return true;
}

QByteArray Audio::recordingSnapshot() const
{
    const auto &c = *connection_;
    PulseLock lock(c.loop);
    return c.input;
}

QByteArray Audio::stopRecording()
{
    auto &c = *connection_;
    PulseLock lock(c.loop);
    ++c.generation;
    if (!c.read()) {
        c.input.clear();
    }
    closeStream(c.microphone);
    c.recording = false;
    return std::exchange(c.input, {});
}

void Audio::preparePlayback()
{
    auto &c = *connection_;
    if (!c.loop) {
        return;
    }
    PulseLock lock(c.loop);
    if (!c.speaker && c.context && pa_context_get_state(c.context) == PA_CONTEXT_READY && !c.openStream(false)) {
        closeStream(c.speaker);
    }
}

bool Audio::play(const QByteArray &pcm, bool complete)
{
    auto &c = *connection_;
    if (!c.initialize()) {
        return false;
    }
    PulseLock lock(c.loop);
    if (!c.connectContext()) {
        return false;
    }
    c.output = pcm;
    c.playing = true;
    c.complete = complete;
    if (!c.speaker && pa_context_get_state(c.context) == PA_CONTEXT_READY && !c.openStream(false)) {
        c.closePlayback();
        return false;
    }
    if (!c.speaker || pa_stream_get_state(c.speaker) != PA_STREAM_READY) {
        return true;
    }
    const auto writable = pa_stream_writable_size(c.speaker);
    return writable != size_t(-1) && c.write(writable);
}

bool Audio::append(const QByteArray &pcm, bool complete)
{
    auto &c = *connection_;
    PulseLock lock(c.loop);
    if (!c.playing || c.complete) {
        return false;
    }
    if (c.offset) {
        c.output.remove(0, std::exchange(c.offset, 0));
    }
    c.output.append(pcm);
    c.complete = complete;
    if (!c.speaker || pa_stream_get_state(c.speaker) != PA_STREAM_READY) {
        return true;
    }
    const auto writable = pa_stream_writable_size(c.speaker);
    return writable != size_t(-1) && c.write(writable);
}

void Audio::cancel()
{
    auto &c = *connection_;
    if (c.loop) {
        PulseLock lock(c.loop);
        c.clear();
    }
}

void Audio::suspend()
{
    if (connection_->loop) {
        connection_ = std::make_unique<Connection>(*this);
    }
}
