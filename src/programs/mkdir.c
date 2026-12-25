#include "../include/programs.h"
#include "../include/fs.h"
#include "../include/shell.h"
char new_path[MAX_PATH_LENGTH];
extern shell_t shell;
int mkdir(int argc, char **argv)
{
    if (argc != 2) {
        return -1; // mkdir command requires exactly one argument
    }
    const char *path = argv[1];
    if (path == NULL || path[0] == '\0') {
        terminal_writestring("cd: Invalid directory\n");
        return -1; // Invalid path
    }
    char new_path[MAX_PATH_LENGTH];
    fs_build_full_path(path, shell.cwd, new_path, MAX_PATH_LENGTH);
    if (fs_mkdir(new_path) < 0) return -1;
    if (fs_flush() < 0) {
        terminal_writestring("mkdir: could not save changes to disk\n");
        return -1;
    }
    return 0;
}
