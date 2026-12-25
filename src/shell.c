#include "include/shell.h"
#include "include/mem.h"
#include "include/strings.h"
static int shell_c_val = 1;
static int shell_t_val = 5;

shell_t shell;
int shell_run_command(char* input, size_t n) {
    // Implement command parsing and execution logic here
    // time to count args and split them into argv
    shell.argc = 0;
    size_t i = 0;
    while (i < n && shell.argc < MAX_ARGS) {
        while (i < n && (input[i] == ' ' || input[i] == '\t')){
            i++;
        }
        if (i >= n) break;
        shell.argv[shell.argc] = &input[i];
        shell.argc++;
        while (i < n && input[i] != ' ' && input[i] != '\t') {
            i++;
        }
        if (i < n) {
            input[i] = '\0'; // Null-terminate the argument
            i++;
        }
    }
    return program_run(shell.argc, shell.argv); // Return 0 for success
}

int shell_exec() {
    shell.running = 1;
    while(1) {
        terminal_writestring(shell.cwd);
        terminal_writestring("> ");
        size_t n = terminal_readline(shell.line_buffer, MAX_LINE_LENGTH);
        if (n > 0) {
            shell_run_command(shell.line_buffer, n);
        }        
    }
    shell.running = 0;
    return 0;
}


int shell_init() {
    //terminal_initialize();
    shell.cwd[0] = '/'; // Set initial current working directory to root
    shell.cwd[1] = '\0';
    memset(shell.line_buffer, 0, MAX_LINE_LENGTH);
    shell.argc = 0; 
    memset(shell.argv, 0, sizeof(shell.argv));
    shell.last_status = 0;
    shell.running = 0;
    thread_args_t args = {shell_c_val, shell_t_val, NULL, "shell"};
    int ret = thread_create(shell_exec, &args);
    if (ret < 0) {
        return -1;
    }
    return 0;
}