#include <scene/image.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/process.h>

#define ELF_PHDR_LIMIT 64U
#define ELF_MAX_PAGES 4096U
#define ELF_LOAD 1U
#define ELF_EXEC 1U
#define ELF_WRITE 2U
#define ELF_READ 4U
#define PAGE_MASK (SCENE_PAGE_SIZE - 1U)

struct __attribute__((packed)) elf_header {
    uint8_t ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t size, phsize, count, shsize, shcount, names;
};

struct __attribute__((packed)) program_header {
    uint32_t type, flags;
    uint64_t offset, address, physical, filesz, memsz, align;
};

_Static_assert(sizeof(struct elf_header) == 64U, "ELF64 header layout");
_Static_assert(sizeof(struct program_header) == 56U, "ELF64 program header layout");

static bool validate(const struct scene_file_image *file, const struct elf_header *h) {
    const uint8_t *id = h->ident;
    if (id[0] != 0x7f || id[1] != 'E' || id[2] != 'L' || id[3] != 'F' ||
        id[4] != 2 || id[5] != 1 || id[6] != 1 || h->type != 2 || h->machine != 62 ||
        h->version != 1 || h->size != sizeof(*h) || h->phsize != sizeof(struct program_header) ||
        h->count == 0 || h->count > ELF_PHDR_LIMIT || h->phoff < h->size ||
        h->phoff > file->size || h->count > (file->size - h->phoff) / h->phsize) {
        return false;
    }
    const struct program_header *ph = (const void *)(file->bytes + h->phoff);
    const uint64_t limit = SCENE_USER_STACK_TOP - SCENE_USER_STACK_SIZE - SCENE_PAGE_SIZE;
    uint64_t previous = SCENE_PAGE_SIZE;
    uint64_t pages = 0;
    bool executable = false;
    for (size_t i = 0; i < h->count; ++i) {
        const struct program_header *s = &ph[i];
        if (s->type == 0 || s->type == 4 || s->type == 6 ||
            (s->type == 0x6474e551U && (s->flags & ELF_EXEC) == 0)) {
            continue; /* NULL, NOTE, PHDR, non-executable GNU_STACK */
        }
        if (s->type != ELF_LOAD || s->filesz > s->memsz || s->offset > file->size ||
            s->filesz > file->size - s->offset || s->address < previous ||
            s->address >= limit || s->memsz > limit - s->address ||
            (s->flags != ELF_READ && s->flags != (ELF_READ | ELF_WRITE) &&
                s->flags != (ELF_READ | ELF_EXEC)) ||
            ((s->address ^ s->offset) & PAGE_MASK) != 0 ||
            (s->align > 1U && ((s->align & (s->align - 1U)) != 0 ||
                ((s->address ^ s->offset) & (s->align - 1U)) != 0))) {
            return false;
        }
        if (s->memsz == 0) {
            continue;
        }
        previous = (s->address + s->memsz + PAGE_MASK) & ~PAGE_MASK;
        pages += (previous - (s->address & ~PAGE_MASK)) / SCENE_PAGE_SIZE;
        if (pages > ELF_MAX_PAGES) {
            return false;
        }
        if ((s->flags & ELF_EXEC) != 0 && h->entry >= s->address &&
            h->entry - s->address < s->filesz) {
            executable = true;
        }
    }
    return executable;
}

bool scene_elf_load(scene_space_id space, const void *image, uintptr_t *entry) {
    const struct scene_file_image *file = image;
    if (entry == 0 || file == 0 || file->bytes == 0 || file->size < sizeof(struct elf_header)) {
        return false;
    }
    const struct elf_header *h = (const void *)file->bytes;
    if (!validate(file, h)) {
        return false;
    }
    const struct program_header *ph = (const void *)(file->bytes + h->phoff);
    for (size_t i = 0; i < h->count; ++i) {
        const struct program_header *s = &ph[i];
        if (s->type != ELF_LOAD || s->memsz == 0) {
            continue;
        }
        uint64_t flags = SCENE_PAGE_USER;
        if ((s->flags & ELF_WRITE) != 0) {
            flags |= SCENE_PAGE_WRITABLE;
        }
        if ((s->flags & ELF_EXEC) != 0) {
            flags |= SCENE_PAGE_EXECUTABLE;
        }
        const uint64_t end = s->address + s->memsz;
        for (uintptr_t page = s->address & ~PAGE_MASK; page < end; page += SCENE_PAGE_SIZE) {
            const size_t skip = page < s->address ? s->address - page : 0;
            const size_t offset = page + skip - s->address;
            const size_t left = offset < s->filesz ? s->filesz - offset : 0;
            const size_t size = left > SCENE_PAGE_SIZE - skip ? SCENE_PAGE_SIZE - skip : left;
            uint8_t first[SCENE_PAGE_SIZE];
            const uint8_t *data = size != 0 ? file->bytes + s->offset + offset : 0;
            if (skip != 0) {
                for (size_t j = 0; j < skip + size; ++j) {
                    first[j] = j < skip ? 0 : data[j - skip];
                }
                data = first;
            }
            if (!scene_space_map(space, page, flags, data, skip + size)) {
                return false; /* spawn rolls back the entire unpublished space */
            }
        }
    }
    *entry = h->entry;
    return true;
}
