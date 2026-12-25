#include "../include/programs.h"
#include "../include/terminal.h"
#include "../include/scheduler.h"
#include "../include/strings.h"

int ps(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "-h") == 0) {
        terminal_writestring("Usage: ps\n");
        terminal_writestring("Displays the list of currently running threads.\n");
        return 0;
    }
    scheduler_print_running_threads();
    return 0;
}
