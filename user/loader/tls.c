#include "tls.h"

struct tls_index {
    uint64_t module, offset;
};

void *__tls_get_addr(const struct tls_index *index) {
    if (!index->module || index->module > MODULE_LIMIT) {
        return 0;
    }
    const struct tls_block *block = &thread_control()->modules[index->module - 1];
    return index->offset < block->size ? block->base + index->offset : 0;
}
