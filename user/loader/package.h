#ifndef SCENE_LOADER_PACKAGE_H
#define SCENE_LOADER_PACKAGE_H

#include "image.h"

#define STORE "/data/Packages"
#define PACKAGE_LIMIT (8U * 1024U * 1024U)
#define PACKAGE_ITEMS 32U
#define HISTORY_LIMIT 1024U

enum role { PROGRAM, PRIVATE, STORE_LIB, SHARED, BIND };
enum source { AUTO, LIB, STORE_SOURCE, USER, SYSTEM };

struct item {
    char name[NAME_LIMIT];
    uint32_t role, offset, size, source;
};

struct package {
    char magic[8], name[32];
    uint32_t version, count, size, checksum, library, reserved;
    struct item items[];
};

struct selection {
    char magic[8];
    uint32_t target, version, content, checksum;
};

struct history {
    uint32_t count, selected, previous, requested;
};

_Static_assert(sizeof(struct item) == 80 && sizeof(struct package) == 64 &&
    sizeof(struct selection) == 24, "SceneOS package layout");

bool library_identity(const char *name);
bool package_name(const char *name, bool library);
uint32_t checksum(void *data, size_t bytes, uint32_t *field);
struct package *package_read(const char *path);
void package_release(struct package *p);
const struct item *find_item(const struct package *p, uint32_t role, const char *name);
void record_path(char path[128], const char *name, uint32_t number);
struct history history(const char *name, uint32_t version);
struct package *selected(const char *name, uint32_t record);
void publish_record(const char *name, uint32_t number, const void *data, size_t size,
    int64_t revision);
void store_begin(void);
void store_validate(void);
void make_store(const char *name);
void list_store(void);
void list_versions(const char *name);
void print_record(const struct package *p);
void link_image(const char *path, const struct package *p, bool trace);
int invoke_program(int argc, char **argv);
void library_load(struct module *m, const struct package *p, bool trace);

#endif
