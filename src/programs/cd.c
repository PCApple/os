#include "../include/programs.h"
#include "../include/fs.h"
#include "../include/terminal.h"
#include "../include/shell.h"
//#include "../include/print.h"

extern shell_t shell;

int cd(int argc, char **argv)
{
    if (argc != 2) {
        terminal_writestring("Usage: cd <directory>\n");
        return -1; // cd command requires exactly one argument
    }
    const char *path = argv[1];
    char new_path[MAX_PATH_LENGTH];
    int ret = fs_build_full_path(path, shell.cwd, (char*) new_path, MAX_PATH_LENGTH);
    if (ret < 0) {
        terminal_writestring("cd: Path too long\n");
        return -1; // Path too long
    }
    //printk("cd: new_path = %s\n", new_path);
    if (fs_is_a_file(new_path)) {
        terminal_writestring("cd: Not a directory: ");
        terminal_writestring(new_path);
        terminal_writestring("\n");
        return -1; // Not a directory
    }
    int fd;
    if ((fd = fs_open(new_path)) < 0){
        terminal_writestring("cd: No such directory: ");
        terminal_writestring(new_path);
        terminal_writestring("\n");
        return -1; // Directory does not exist
    } else {
        // Update the shell's current working directory
        if (strlen(new_path) >= sizeof(shell.cwd)) {
            terminal_writestring("cd: Path too long\n");
            fs_close(fd); // Close the file descriptor before returning
            return -1; // Path too long
        }
        memset(shell.cwd, 0, sizeof(shell.cwd)); // Clear the current working directory
        strncpy(shell.cwd, new_path, strlen((const char*)new_path));
        shell.cwd[sizeof(shell.cwd) - 1] = '\0'; // Ensure null-termination
        fs_close(fd); // Close the file descriptor after checking
        return 0;
    }
    
}