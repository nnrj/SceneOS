#include <scene/image.h>
#include <scene/memory.h>
#include <scene/paging.h>
#include <scene/physical.h>
#include <scene/process.h>

#define ELF_PHDR_LIMIT 64U
#define ELF_MAX_PAGES 4096U
#define ELF_LOAD 1U
#define ELF_TLS 7U
#define ELF_TLS_LIMIT (64U * 1024U)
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

/* x86-64 local-exec (Variant II): TP addresses a self pointer. The static
 * block precedes TP and must match p_vaddr modulo p_align, even for a
 * template starting partway through an alignment unit. */
static const uintptr_t thread_pointer =
    SCENE_USER_STACK_TOP - SCENE_USER_STACK_SIZE - 2U * SCENE_PAGE_SIZE;

static uintptr_t tls_begin(const struct program_header *tls) {
    const uint64_t mask = tls->align > 1U ? tls->align - 1U : 0;
    const uint64_t padding = (0U - tls->address - tls->memsz) & mask;
    return thread_pointer - tls->memsz - padding;
}

static bool valid_tls(const struct scene_file_image *file, const struct program_header *tls,
        const struct program_header *ph, size_t count, uintptr_t image_end) {
    if (tls->flags != ELF_READ || tls->memsz == 0 || tls->memsz > ELF_TLS_LIMIT ||
        tls->filesz > tls->memsz || tls->offset > file->size ||
        tls->filesz > file->size - tls->offset || tls->address < SCENE_PAGE_SIZE ||
        tls->address > thread_pointer - tls->memsz || tls->align > SCENE_PAGE_SIZE ||
        (tls->align > 1U && ((tls->align & (tls->align - 1U)) != 0 ||
            ((tls->address ^ tls->offset) & (tls->align - 1U)) != 0)) ||
        image_end > (tls_begin(tls) & ~PAGE_MASK) - SCENE_PAGE_SIZE) {
        return false;
    }
    /* A pure .tbss block needs no file-backed bytes. */
    if (tls->filesz == 0) {
        return true;
    }
    for (size_t i = 0; i < count; ++i) {
        const struct program_header *load = &ph[i];
        if (load->type != ELF_LOAD || (load->flags & ELF_EXEC) != 0 ||
            tls->address < load->address || tls->offset < load->offset) {
            continue;
        }
        const uint64_t delta = tls->address - load->address;
        if (delta == tls->offset - load->offset && delta <= load->filesz &&
            tls->filesz <= load->filesz - delta) {
            return true;
        }
    }
    return false;
}

static bool header_valid(const struct scene_file_image *file, const struct elf_header *h,
        uint16_t type) {
    const uint8_t *id = h->ident;
    if (id[0] != 0x7f || id[1] != 'E' || id[2] != 'L' || id[3] != 'F' ||
        id[4] != 2 || id[5] != 1 || id[6] != 1 || h->type != type || h->machine != 62 ||
        h->version != 1 || h->size != sizeof(*h) || h->phsize != sizeof(struct program_header) ||
        h->count == 0 || h->count > ELF_PHDR_LIMIT || h->phoff < h->size ||
        h->phoff > file->size || h->count > (file->size - h->phoff) / h->phsize) {
        return false;
    }
    return true;
}

bool scene_elf_interpreted(const struct scene_file_image *file) {
    if (!file || !file->bytes || file->size < sizeof(struct elf_header)) {
        return false;
    }
    const struct elf_header *h = (const void *)file->bytes;
    if (!header_valid(file, h, 3)) {
        return false;
    }
    const struct program_header *ph = (const void *)(file->bytes + h->phoff);
    bool interpreter = false, dynamic = false;
    for (size_t i = 0; i < h->count; ++i) {
        const struct program_header *s = &ph[i];
        if (s->type == 3) {
            if (interpreter || s->filesz != sizeof(SCENE_INTERPRETER) ||
                s->offset > file->size || s->filesz > file->size - s->offset ||
                memcmp(file->bytes + s->offset, SCENE_INTERPRETER, sizeof(SCENE_INTERPRETER))) {
                return false;
            }
            interpreter = true;
        } else if (s->type == 2) {
            if (dynamic) {
                return false;
            }
            dynamic = true;
        }
    }
    return interpreter && dynamic;
}

static bool validate(const struct scene_file_image *file, const struct elf_header *h,
        const struct program_header **tls) {
    if (!header_valid(file, h, 2)) {
        return false;
    }
    const struct program_header *ph = (const void *)(file->bytes + h->phoff);
    const uint64_t limit = SCENE_USER_STACK_TOP - SCENE_USER_STACK_SIZE - SCENE_PAGE_SIZE;
    uint64_t previous = SCENE_PAGE_SIZE;
    uint64_t pages = 0;
    bool executable = false;
    for (size_t i = 0; i < h->count; ++i) {
        const struct program_header *s = &ph[i];
        if (s->type == ELF_TLS) {
            if (*tls != 0) {
                return false;
            }
            *tls = s;
            continue;
        }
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
    return executable && (*tls == 0 || valid_tls(file, *tls, ph, h->count, previous));
}

static bool install_tls(scene_space_id space, const struct scene_file_image *file,
        const struct program_header *tls) {
    const uintptr_t begin = tls_begin(tls);
    for (uintptr_t page = begin & ~PAGE_MASK; page <= thread_pointer; page += SCENE_PAGE_SIZE) {
        if (!scene_space_map(space, page, SCENE_PAGE_USER | SCENE_PAGE_WRITABLE, 0, 0)) {
            return false;
        }
    }
    return (tls->filesz == 0 || scene_space_write(space, begin,
        file->bytes + tls->offset, tls->filesz)) &&
        scene_space_write(space, thread_pointer, &thread_pointer, sizeof(thread_pointer));
}

bool scene_elf_load(scene_space_id space, const void *image, struct scene_image_start *start) {
    const struct scene_file_image *file = image;
    if (start == 0 || file == 0 || file->bytes == 0 || file->size < sizeof(struct elf_header)) {
        return false;
    }
    const struct elf_header *h = (const void *)file->bytes;
    const struct program_header *tls = 0;
    if (!validate(file, h, &tls)) {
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
    if (tls != 0 && !install_tls(space, file, tls)) {
        return false;
    }
    *start = (struct scene_image_start){h->entry, tls != 0 ? thread_pointer : 0};
    return true;
}
