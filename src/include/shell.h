#include <stddef.h>
#include "terminal.h"
#include "utils.h"
#include "thread.h"
#include "programs.h"
#include "fs.h"
#define MAX_PATH_LENGTH 256
#define MAX_LINE_LENGTH 128
#define MAX_ARGS 16

typedef struct shell {
    char line_buffer[MAX_LINE_LENGTH];
    char cwd[MAX_PATH_LENGTH];
    char* argv[MAX_ARGS];
    uint32_t argc;
    uint32_t last_status;
    uint32_t running;
}shell_t;

extern shell_t shell;
int shell_build_full_path(const char* path);
int shell_run_command(char* input, size_t n);
int shell_exec();
int shell_init();