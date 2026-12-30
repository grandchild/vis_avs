#include "platform.h"

int min(int a, int b) { return a > b ? b : a; }
int max(int a, int b) { return a < b ? b : a; }

// Yes, these includes should come _after_ min/max are defined.
// Otherwise MSVC will complain: "error C2059: syntax error: '<parameter-list>'"
// TODO [clean][bug]: Fix cleanly or ensure that min/max still works as intended on
//                    Windows.
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

unsigned int umin(unsigned int a, unsigned int b) { return a > b ? b : a; }
unsigned int umax(unsigned int a, unsigned int b) { return a < b ? b : a; }

static uint32_t g_msvcrt_rand_state = 0x4141f00dU;
static bool g_rand_seed_set = false;
static FILE* g_rand_trace_file = NULL;
static uint64_t g_rand_trace_index = 0;

static void rand_init_if_needed(void) {
    static bool initialized = false;
    if (initialized) {
        return;
    }
    initialized = true;
    const char* path = getenv("AVS_RAND_TRACE");
    if (path != NULL && path[0] != '\0') {
        g_rand_trace_file = fopen(path, "w");
    }
    const char* seed = getenv("AVS_RAND_SEED");
    if (seed == NULL || seed[0] == '\0') {
        return;
    }
    char* end = NULL;
    errno = 0;
    unsigned long long value = strtoull(seed, &end, 10);
    if (seed[0] < '0' || seed[0] > '9' || *end != '\0' || errno == ERANGE
        || value > UINT32_MAX) {
        log_warn("Ignoring invalid AVS_RAND_SEED: %s", seed);
        return;
    }
    g_msvcrt_rand_state = (uint32_t)value;
    g_rand_seed_set = true;
    if (g_rand_trace_file != NULL) {
        fprintf(g_rand_trace_file, "seed %" PRIu32 "\n", g_msvcrt_rand_state);
        fflush(g_rand_trace_file);
    }
}
int rand_seed_is_set(void) {
    rand_init_if_needed();
    return g_rand_seed_set;
}
int rand_int(void) {
    rand_init_if_needed();
    int value;
    if (!g_rand_seed_set) {
        value = rand();
    } else {
        g_msvcrt_rand_state = g_msvcrt_rand_state * 214013u + 2531011u;
        value = (int)((g_msvcrt_rand_state >> 16) & 0x7fffu);
    }
    if (g_rand_trace_file != NULL) {
        fprintf(g_rand_trace_file,
                "%" PRIu64 " value=%d state=%u seeded=%d\n",
                g_rand_trace_index++,
                value,
                g_msvcrt_rand_state,
                g_rand_seed_set ? 1 : 0);
        fflush(g_rand_trace_file);
    }
    return value;
}

static FILE* log_file;
static bool log_no_stderr;

enum LogLevel g_log_level = LOG_WARN;
void log_set_out_file(FILE* file) { log_file = file; }
void log_disable_stderr() { log_no_stderr = true; }
void log_set_level(enum LogLevel level) { g_log_level = level; }
#define LOG(level)                                                                  \
    if (g_log_level <= LOG_##level) {                                               \
        const char* prefix = #level;                                                \
        uint64_t time = timer_ms();                                                 \
        char time_str[32];                                                          \
        snprintf(time_str, 32, "%" PRIu64 ".%03" PRIu64, time / 1000, time % 1000); \
        size_t fmt_str_len = strlen(time_str) + strlen(" ") + strlen(prefix)        \
                             + strlen(": ") + strnlen(fmt, 1024) + strlen("\n")     \
                             + sizeof('\0');                                        \
        char* log_fmt_str = (char*)calloc(fmt_str_len, sizeof(char));               \
        strcpy(log_fmt_str, time_str);                                              \
        strcat(log_fmt_str, " ");                                                   \
        strcat(log_fmt_str, prefix);                                                \
        strcat(log_fmt_str, ": ");                                                  \
        strncat(log_fmt_str, fmt, 1024);                                            \
        strcat(log_fmt_str, "\n");                                                  \
        va_list args;                                                               \
        va_start(args, fmt);                                                        \
        if (!log_no_stderr) {                                                       \
            vfprintf(stderr, log_fmt_str, args);                                    \
        }                                                                           \
        if (log_file != NULL) {                                                     \
            vfprintf(log_file, log_fmt_str, args);                                  \
        }                                                                           \
    }
#ifdef DEBUG
void log_debug(const char* fmt, ...) { LOG(DEBUG); }
#endif
void log_info(const char* fmt, ...) { LOG(INFO); }
void log_warn(const char* fmt, ...) { LOG(WARN); }
void log_err(const char* fmt, ...) { LOG(ERR); }
