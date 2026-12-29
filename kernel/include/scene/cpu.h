#ifndef SCENE_CPU_H
#define SCENE_CPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct scene_boot_info;

bool scene_cpu_init(const struct scene_boot_info *info);
size_t scene_cpu_count(void);
size_t scene_cpu_current(void);
/* Online xAPIC processors only. Outputs must be non-null and distinct. */
bool scene_cpu_identity(size_t index, uint32_t *apic_id, uint32_t *acpi_uid);

typedef void (*scene_cpu_job)(size_t index, void *context);
/* BSP only. All CPUs including the caller execute once, then join.
 * No sleeping, scheduling, address space changes or BSP services in a job.
 * A checked read from a pinned space is allowed. */
bool scene_cpu_run_all(scene_cpu_job job, void *context);

#endif
