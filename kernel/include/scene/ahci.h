#ifndef SCENE_AHCI_H
#define SCENE_AHCI_H

#include <scene/block.h>

/* Dedicated SATA adapter on the SceneOS Q35 profile. Bind only a positively
 * identified data disk. Call probe/close from bootstrap with the FIFO stopped. */
enum scene_block_result scene_ahci_probe(const char *serial, struct scene_block_device *out);
bool scene_ahci_close(struct scene_block_device *device);
uint64_t scene_ahci_interrupts(void);

#endif
