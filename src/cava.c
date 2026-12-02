#include "cava.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "config.h"

static pthread_mutex_t cava_mutex = PTHREAD_MUTEX_INITIALIZER;
static pthread_t cava_thread;
static int cava_thread_alive = 0;
static volatile sig_atomic_t cava_running = 0;
static pid_t cava_pid = -1;
static FILE* cava_pipe = NULL;
static char cava_conf_path[256];
static int cava_bars_n = 0;
static int cava_target_n = 0;
static float cava_target[VISUALIZER_MAX_BARS];
static float cava_level[VISUALIZER_MAX_BARS];

static int cava_binary_available(void) {
    const char* path = getenv("PATH");
    if (path == NULL) {
        return 0;
    }

    char candidate[4096];
    const char* cursor = path;

    while (*cursor != '\0') {
        const char* colon = strchr(cursor, ':');
        size_t dir_len = colon ? (size_t)(colon - cursor) : strlen(cursor);

        if (dir_len > 0 && dir_len < sizeof(candidate) - 16) {
            int written = snprintf(candidate, sizeof(candidate), "%.*s/cava", (int)dir_len, cursor);
            if (written > 0 && (size_t)written < sizeof(candidate) && access(candidate, X_OK) == 0) {
                return 1;
            }
        }

        if (colon == NULL) {
            break;
        }
        cursor = colon + 1;
    }

    return 0;
}

static void* cava_reader(void* arg) {
    (void)arg;

    char line[8192];
    float parsed[VISUALIZER_MAX_BARS];

    while (cava_running && cava_pipe != NULL) {
        if (fgets(line, sizeof(line), cava_pipe) == NULL) {
            break;
        }

        int count = 0;
        char* cursor = line;

        while (count < cava_bars_n) {
            while (*cursor == ' ' || *cursor == ';' || *cursor == '\r') {
                cursor++;
            }
            if (*cursor == '\0' || *cursor == '\n') {
                break;
            }

            char* end = NULL;
            long value = strtol(cursor, &end, 10);
            if (end == cursor) {
                break;
            }

            if (value < 0) {
                value = 0;
            }
            if (value > VISUALIZER_RANGE) {
                value = VISUALIZER_RANGE;
            }

            parsed[count++] = (float)value;
            cursor = end;
        }

        if (count > 0) {
            pthread_mutex_lock(&cava_mutex);
            for (int i = 0; i < count; i++) {
                cava_target[i] = parsed[i];
            }
            cava_target_n = count;
            pthread_mutex_unlock(&cava_mutex);
        }
    }

    cava_running = 0;
    return NULL;
}

int cava_start(int bars, int framerate) {
    if (cava_running || cava_thread_alive) {
        return 0;
    }

    if (bars < 1) {
        bars = 1;
    }
    if (bars > VISUALIZER_MAX_BARS) {
        bars = VISUALIZER_MAX_BARS;
    }
    if (framerate < 10) {
        framerate = 10;
    }
    if (framerate > 120) {
        framerate = 120;
    }

    if (!cava_binary_available()) {
        return -1;
    }

    int written = snprintf(cava_conf_path, sizeof(cava_conf_path), "/tmp/ngsmp_cava_%d.conf", (int)getpid());
    if (written <= 0 || (size_t)written >= sizeof(cava_conf_path)) {
        cava_conf_path[0] = '\0';
        return -1;
    }

    FILE* conf = fopen(cava_conf_path, "w");
    if (conf == NULL) {
        cava_conf_path[0] = '\0';
        return -1;
    }

    fprintf(conf,
            "[general]\n"
            "bars = %d\n"
            "framerate = %d\n"
            "[output]\n"
            "method = raw\n"
            "raw_target = /dev/stdout\n"
            "data_format = ascii\n"
            "ascii_max_range = %d\n",
            bars,
            framerate,
            VISUALIZER_RANGE);
    fclose(conf);

    int pipefd[2];
    if (pipe(pipefd) != 0) {
        remove(cava_conf_path);
        cava_conf_path[0] = '\0';
        return -1;
    }

    cava_pid = fork();
    if (cava_pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        remove(cava_conf_path);
        cava_conf_path[0] = '\0';
        return -1;
    }

    if (cava_pid == 0) {
        close(pipefd[0]);

        setsid();

        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO) {
                close(devnull);
            }
        }
        if (dup2(pipefd[1], STDOUT_FILENO) < 0) {
            _exit(127);
        }
        if (pipefd[1] != STDOUT_FILENO) {
            close(pipefd[1]);
        }
        execlp("cava", "cava", "-p", cava_conf_path, (char*)NULL);
        _exit(127);
    }

    close(pipefd[1]);
    cava_pipe = fdopen(pipefd[0], "r");
    if (cava_pipe == NULL) {
        close(pipefd[0]);
        kill(cava_pid, SIGTERM);
        waitpid(cava_pid, NULL, 0);
        cava_pid = -1;
        remove(cava_conf_path);
        cava_conf_path[0] = '\0';
        return -1;
    }
    setvbuf(cava_pipe, NULL, _IOLBF, 0);

    cava_bars_n = bars;
    cava_target_n = 0;
    memset(cava_target, 0, sizeof(cava_target));
    memset(cava_level, 0, sizeof(cava_level));

    cava_running = 1;
    if (pthread_create(&cava_thread, NULL, cava_reader, NULL) != 0) {
        cava_running = 0;
        fclose(cava_pipe);
        cava_pipe = NULL;
        kill(cava_pid, SIGTERM);
        waitpid(cava_pid, NULL, 0);
        cava_pid = -1;
        remove(cava_conf_path);
        cava_conf_path[0] = '\0';
        cava_bars_n = 0;
        return -1;
    }

    cava_thread_alive = 1;
    return 0;
}

void cava_stop(void) {
    cava_running = 0;

    if (cava_pid > 0) {
        kill(cava_pid, SIGTERM);

        int status = 0;
        int exited = 0;
        for (int i = 0; i < 25; i++) {
            pid_t result = waitpid(cava_pid, &status, WNOHANG);
            if (result == cava_pid || result < 0) {
                exited = 1;
                break;
            }
            struct timespec pause = {0, 10000000L};
            nanosleep(&pause, NULL);
        }

        if (!exited) {
            kill(cava_pid, SIGKILL);
            waitpid(cava_pid, &status, 0);
        }

        cava_pid = -1;
    }

    if (cava_thread_alive) {
        pthread_join(cava_thread, NULL);
        cava_thread_alive = 0;
    }

    if (cava_pipe != NULL) {
        fclose(cava_pipe);
        cava_pipe = NULL;
    }

    if (cava_conf_path[0] != '\0') {
        remove(cava_conf_path);
        cava_conf_path[0] = '\0';
    }

    pthread_mutex_lock(&cava_mutex);
    cava_bars_n = 0;
    cava_target_n = 0;
    memset(cava_target, 0, sizeof(cava_target));
    memset(cava_level, 0, sizeof(cava_level));
    pthread_mutex_unlock(&cava_mutex);
}

int cava_is_running(void) {
    return cava_running && cava_thread_alive;
}

int cava_bar_count(void) {
    int n;
    pthread_mutex_lock(&cava_mutex);
    n = cava_bars_n;
    pthread_mutex_unlock(&cava_mutex);
    return n;
}

int cava_snapshot(float* out, int max_bars) {
    if (out == NULL || max_bars <= 0) {
        return 0;
    }

    pthread_mutex_lock(&cava_mutex);

    int n = cava_bars_n;
    if (n > max_bars) {
        n = max_bars;
    }

    for (int i = 0; i < n; i++) {
        float target = (i < cava_target_n) ? cava_target[i] / (float)VISUALIZER_RANGE : 0.0f;
        float level = cava_level[i];
        float speed = (target > level) ? 0.65f : 0.18f;

        level += (target - level) * speed;
        if (level < 0.0f) {
            level = 0.0f;
        }
        if (level > 1.0f) {
            level = 1.0f;
        }

        cava_level[i] = level;
        out[i] = level;
    }

    pthread_mutex_unlock(&cava_mutex);
    return n;
}
