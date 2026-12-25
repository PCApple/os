#include "../include/programs.h"
#include "../include/terminal.h"

int clear(int argc, char **argv)
{
    if (argc > 1) {
        return -1; // clear command does not take any arguments
    }
    terminal_clear();
    return 0;
}
