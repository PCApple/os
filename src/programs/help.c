#include "../include/programs.h"
#include "../include/terminal.h"
#include "../include/strings.h"

int help(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "-h") == 0) {
        terminal_writestring("Usage: help\n");
        terminal_writestring("Displays a list of available commands.\n");
        return 0;
    }
    terminal_writestring(
        "Available commands\n"
        "  echo [text]   Print text followed by a newline.\n"
        "  clear         Clear the screen.\n"
        "  ps            List threads and their states.\n"
        "  help          Show this list.\n"
        "  cd <path>     Change directory.\n"
        "  mkdir <path>  Create a directory.\n"
        "  ls [path]     List directory entries.\n");
    return 0;
}
