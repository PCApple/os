#ifndef CASOS_PROGRAMS_H
#define CASOS_PROGRAMS_H

#include <stddef.h>
#include <stdint.h>
#include "utils.h"
#include "mem.h"
#include "strings.h"
#include "print.h"
#define MAX_NAME_SIZE 16
#define MAX_PROGS 16
typedef struct program {
    char name[MAX_NAME_SIZE];
    uint32_t c;
    uint32_t t;
    uint32_t flags;
    size_t stack_size;
    int (*main)(int argc, char**argv);
} program_t;

int echo(int argc, char **argv);
int clear(int argc, char **argv);
int ps(int argc, char **argv);
int help(int argc, char**argv);
int cd(int argc, char**argv);

int program_run(int argc, char** argv);
int program_register(char* name, size_t name_len, uint32_t c, uint32_t t, uint32_t flags, size_t stack, int(*func)(int,char**));
int program_init();

#endif /* CASOS_PROGRAMS_H */
