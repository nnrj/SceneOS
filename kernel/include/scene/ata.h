#ifndef SCENE_ATA_H
#define SCENE_ATA_H

#include <scene/block.h>

/* Probe the primary legacy ATA channel. Only the designated guest disk
 * identified by its exact serial is returned. */
enum scene_block_result scene_ata_probe(const char *serial, struct scene_block_device *device);

#endif
