#include "../include/programs.h"
#include "../include/terminal.h"

int echo(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) {
        terminal_writestring(argv[i]);
        if (i < argc - 1) {
            terminal_putchar(' ');
        }
    }
    terminal_putchar('\n');
    return 0;
}