/*
 * aaudio_pipe.c — Minimal native Android AAudio FIFO player for go-librespot.
 * Reads raw 44100 Hz, 2-channel, s16le PCM from a named FIFO and writes it
 * through Android AAudio (AAUDIO_SHARING_MODE_SHARED) so AudioFlinger mixes
 * it cleanly with View Assist TTS and chimes. No APK, no JVM, no ALSA lock.
 */

#include <aaudio/AAudio.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define SAMPLE_RATE 44100
#define CHANNELS 2
#define BYTES_PER_FRAME (CHANNELS * (int)sizeof(int16_t))
#define BUF_BYTES 16384
#define POLL_TIMEOUT_MS 500
#define IDLE_CLOSE_TICKS 6 /* ~3s without audio -> release AAudio stream */
#define WRITE_TIMEOUT_NS 500000000LL

static volatile sig_atomic_t g_running = 1;

static void on_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static void close_stream(AAudioStream **stream) {
    if (*stream) {
        AAudioStream_requestStop(*stream);
        AAudioStream_close(*stream);
        *stream = NULL;
    }
}

static AAudioStream *open_stream(void) {
    AAudioStreamBuilder *builder = NULL;
    AAudioStream *stream = NULL;
    aaudio_result_t res;

    res = AAudio_createStreamBuilder(&builder);
    if (res != AAUDIO_OK || !builder) {
        fprintf(stderr, "aaudio_pipe: createStreamBuilder failed: %s\n",
                AAudio_convertResultToText(res));
        return NULL;
    }

    AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setSampleRate(builder, SAMPLE_RATE);
    AAudioStreamBuilder_setChannelCount(builder, CHANNELS);
    AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setPerformanceMode(builder, AAUDIO_PERFORMANCE_MODE_NONE);
    AAudioStreamBuilder_setUsage(builder, AAUDIO_USAGE_MEDIA);
    AAudioStreamBuilder_setContentType(builder, AAUDIO_CONTENT_TYPE_MUSIC);

    res = AAudioStreamBuilder_openStream(builder, &stream);
    AAudioStreamBuilder_delete(builder);
    if (res != AAUDIO_OK || !stream) {
        fprintf(stderr, "aaudio_pipe: openStream failed: %s\n",
                AAudio_convertResultToText(res));
        return NULL;
    }

    res = AAudioStream_requestStart(stream);
    if (res != AAUDIO_OK) {
        fprintf(stderr, "aaudio_pipe: requestStart failed: %s\n",
                AAudio_convertResultToText(res));
        AAudioStream_close(stream);
        return NULL;
    }

    return stream;
}

static int open_fifo(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        if (mkfifo(path, 0660) != 0 && errno != EEXIST) {
            fprintf(stderr, "aaudio_pipe: mkfifo(%s) failed: %s\n",
                    path, strerror(errno));
            return -1;
        }
    }
    int fd = open(path, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        fprintf(stderr, "aaudio_pipe: open(%s) failed: %s\n",
                path, strerror(errno));
    }
    return fd;
}

int main(int argc, char **argv) {
    const char *fifo_path = (argc > 1) ? argv[1] : "/data/adb/go_librespot/audio.fifo";
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    signal(SIGPIPE, SIG_IGN);

    setvbuf(stderr, NULL, _IOLBF, 0);
    fprintf(stderr, "aaudio_pipe: starting on FIFO %s (%d Hz, %d ch, s16le)\n",
            fifo_path, SAMPLE_RATE, CHANNELS);

    uint8_t buf[BUF_BYTES];
    size_t carry = 0;
    int fd = -1;
    AAudioStream *stream = NULL;
    int idle_ticks = 0;

    while (g_running) {
        if (fd < 0) {
            fd = open_fifo(fifo_path);
            if (fd < 0) {
                usleep(500000);
                continue;
            }
        }

        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;
        pfd.revents = 0;

        int pr = poll(&pfd, 1, POLL_TIMEOUT_MS);
        if (pr < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "aaudio_pipe: poll error: %s\n", strerror(errno));
            usleep(100000);
            continue;
        }

        if (pr == 0) {
            if (stream && ++idle_ticks >= IDLE_CLOSE_TICKS) {
                close_stream(&stream);
                idle_ticks = 0;
            }
            continue;
        }

        if (pfd.revents & POLLIN) {
            ssize_t n = read(fd, buf + carry, sizeof(buf) - carry);
            if (n > 0) {
                idle_ticks = 0;
                size_t total = carry + (size_t)n;
                size_t usable = (total / BYTES_PER_FRAME) * BYTES_PER_FRAME;
                carry = total - usable;

                if (usable > 0) {
                    if (!stream) {
                        stream = open_stream();
                        if (!stream) {
                            usleep(200000);
                            continue;
                        }
                    }

                    int32_t frames = (int32_t)(usable / BYTES_PER_FRAME);
                    const uint8_t *ptr = buf;
                    while (frames > 0 && g_running) {
                        aaudio_result_t w = AAudioStream_write(
                            stream, ptr, frames, WRITE_TIMEOUT_NS);
                        if (w < 0) {
                            fprintf(stderr, "aaudio_pipe: write error: %s\n",
                                    AAudio_convertResultToText(w));
                            close_stream(&stream);
                            break;
                        }
                        ptr += (size_t)w * BYTES_PER_FRAME;
                        frames -= w;
                    }
                }

                if (carry > 0) {
                    memmove(buf, buf + usable, carry);
                }
            } else if (n == 0) {
                /* Writer closed FIFO; reopen so we catch the next session. */
                close(fd);
                fd = -1;
                carry = 0;
                if (stream && ++idle_ticks >= IDLE_CLOSE_TICKS) {
                    close_stream(&stream);
                    idle_ticks = 0;
                }
                usleep(50000);
            } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
                fprintf(stderr, "aaudio_pipe: read error: %s\n", strerror(errno));
                close(fd);
                fd = -1;
                carry = 0;
                usleep(100000);
            }
        } else if (pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) {
            close(fd);
            fd = -1;
            carry = 0;
            if (stream && ++idle_ticks >= IDLE_CLOSE_TICKS) {
                close_stream(&stream);
                idle_ticks = 0;
            }
            usleep(50000);
        }
    }

    close_stream(&stream);
    if (fd >= 0) close(fd);
    fprintf(stderr, "aaudio_pipe: exited cleanly\n");
    return 0;
}
