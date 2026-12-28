#ifndef SCENE_FAT_NAME_H
#define SCENE_FAT_NAME_H

#include <scene/abi.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define FAT_NAME_PARTS 20U
#define FAT_NAME_UNITS 13U
#define FAT_NAME_LIMIT 255U
#define FAT_NAME_ATTR 0x0fU
#define FAT_ALIAS_LIMIT 65536U

struct fat_string {
    uint16_t unit[FAT_NAME_PARTS * FAT_NAME_UNITS];
    uint16_t length;
};

struct fat_name {
    struct fat_string text;
    uint8_t key[11];
    uint8_t parts;
};

struct fat_parts {
    struct fat_string text;
    uint8_t count;
    uint8_t next;
    uint8_t check;
};

int fat_parse_name(struct fat_name *name, const char *input);
void fat_make_alias(const struct fat_string *text, uint32_t number, uint8_t key[11]);
uint32_t fat_alias_number(const struct fat_string *base, const struct fat_string *other);
bool fat_match(const struct fat_string *text, const struct fat_string *other);
bool fat_short_text(const uint8_t *entry, struct fat_string *text);
int fat_display(const struct fat_string *text, char *output, size_t capacity);
void fat_put_part(const struct fat_name *name, uint8_t index, uint8_t entry[32]);
bool fat_get_part(struct fat_parts *parts, const uint8_t *entry);
bool fat_finish_parts(struct fat_parts *parts, const uint8_t *entry);

#endif
