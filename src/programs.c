#include "include/programs.h"
#include "include/utils.h"
#include "include/mem.h"
#include "include/strings.h"
#include "include/print.h"




program_t progs[MAX_PROGS];
int program_run(int argc, char **argv) {
    if (argc < 1) {
        return -1; // No program name provided
    }
    for (int i = 0; i < MAX_PROGS; i++) {
        if (strcmp(progs[i].name, argv[0]) == 0) {
            int ret = progs[i].main(argc, argv);
            if (ret < 0) {
                printk("Program %s exited with error code %d\n", argv[0], ret);
            }

            return ret;
        }
    }
    printk("Program not found: %s\n", argv[0]);
    return -1; // Program not found
}
int program_register(char *name, size_t name_len, uint32_t c, uint32_t t,
                     uint32_t flags, size_t stack, int (*func)(int, char **))
{
        for (int i = 0; i < MAX_PROGS; i++){
            if (progs[i].name[0] == '\0') {
                size_t copy_len = name_len < MAX_NAME_SIZE - 1 ? name_len : MAX_NAME_SIZE - 1;
                memcpy(progs[i].name, name, copy_len);
                progs[i].name[copy_len] = '\0';
                progs[i].c = c;
                progs[i].t = t;
                progs[i].flags = flags;
                progs[i].stack_size = stack;
                progs[i].main = func;
                return 0;
            }
        }
        return -1; // No empty slot found
}

int program_init(void)
{
    program_register("echo", 4, 1, 5, 0, PAGE_PAYLOAD_SIZE, echo);
    program_register("clear", 5, 1, 5, 0, PAGE_PAYLOAD_SIZE, clear);
    program_register("ps", 2, 1, 5, 0, PAGE_PAYLOAD_SIZE, ps);
    program_register("help", 4, 1, 5, 0, PAGE_PAYLOAD_SIZE, help);
    program_register("cd", 2, 1, 5, 0, PAGE_PAYLOAD_SIZE, cd);
    program_register("mkdir", 5, 1, 5, 0, PAGE_PAYLOAD_SIZE, mkdir);
    program_register("ls", 2, 1, 5, 0, PAGE_PAYLOAD_SIZE, ls);
    return 0;
}
