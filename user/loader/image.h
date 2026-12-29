#ifndef SCENE_LOADER_IMAGE_H
#define SCENE_LOADER_IMAGE_H

#include <scene.h>
#include <stdbool.h>
#include <string.h>
#include "tls.h"

#define PAGE 4096ULL
#define PH_LIMIT 32U
#define NAME_LIMIT 64U
#define PT_LOAD 1U
#define RW 6U
#define RX 5U
#define RO 4U

struct segment {
    uint32_t type, flags;
    uint64_t offset, address, physical, filesz, memsz, align;
};

struct symbol {
    uint32_t name;
    uint8_t info, other;
    uint16_t section;
    uint64_t value, size;
};

struct relocation {
    uint64_t target, info;
    int64_t addend;
};

struct table {
    const struct relocation *entries;
    size_t count;
};

struct hooks {
    uintptr_t function;
    const uintptr_t *array;
    size_t count;
};

struct module {
    const char *name;
    uint8_t *base;
    uint64_t entry;
    struct segment ph[PH_LIMIT];
    size_t segments;
    const struct segment *dynamic, *tls, *relro;
    struct tls_block *block;
    const char *strings;
    size_t string_size;
    const struct symbol *symbols;
    size_t symbol_count;
    struct table data, plt;
    struct hooks init, fini;
    struct module *needs[MODULE_LIMIT];
    size_t count;
    bool visited, library;
};

extern struct module modules[MODULE_LIMIT];
extern size_t module_count;

_Noreturn void fail(const char *reason, const char *name);
struct module *require_library(const char *name);
void map_image(struct module *m, const char *path, bool program);
bool contains(const struct module *m, uint64_t offset, uint64_t length, unsigned flags);
bool in_relro(const struct module *m, uint64_t address, uint64_t size);
void protect_image(const struct module *m);
void parse_dynamic(struct module *m, bool program);
void map_bytes(struct module *m, const uint8_t *image, size_t bytes, bool program);
void relocate(struct module *m);
void check_hooks(const struct module *m);

#endif
