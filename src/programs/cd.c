#include "../include/programs.h"

int cd(int argc, char **argv)
{
    if (argc != 2) {
        return -1; // cd command requires exactly one argument
    }
    return 0;
}