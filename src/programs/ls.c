#include "../include/programs.h"
#include "../include/fs.h"
#include "../include/shell.h"

extern shell_t shell;
int ls(int argc, char **argv)
{
    char new_path[MAX_PATH_LENGTH];
    if (argc > 2) {
        terminal_writestring("Usage: ls [directory]\n");
        return -1;
    }

    const char *path = argv[1];
    if (argc == 1) {
        path = shell.cwd;
    } else if (path[0] != '/') {
        if (strlen(shell.cwd) + strlen(path) + 1 >= MAX_PATH_LENGTH) {
            return -1; // Path too long
        }
        for (size_t i = 0; i < strlen(shell.cwd); i++) {
            new_path[i] = shell.cwd[i];
        }
        new_path[strlen(shell.cwd)] = '/';
        for (size_t i = 0; i < strlen(path); i++) {
            new_path[strlen(shell.cwd) + 1 + i] = path[i];
        }
        new_path[strlen(shell.cwd) + 1 + strlen(path)] = '\0';
        path = new_path;
    }
    int fd = fs_open(path);
    if (fd < 0) return -1;

    dir_entry_t entry;
    int more;
    do {
        more = fs_readdir(fd, (char *)&entry);
        if (more < 0) break;
        entry.filename[MAX_FILENAME_LEN] = '\0';
        if (entry.filename[0]) {
            terminal_writestring(entry.filename);
            terminal_putchar('\n');
        }
    } while (more);
    fs_close(fd);
    return more;
}
