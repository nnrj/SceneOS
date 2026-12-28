#ifndef SCENE_X86_64_RING3_TEST_H
#define SCENE_X86_64_RING3_TEST_H

#include <scene/interrupts.h>

#define SCENE_RING3_TEST_VECTOR 0x80U

void scene_ring3_test_gate(bool enabled);
void scene_ring3_test_dispatch(struct scene_interrupt_frame *frame);
void scene_ring3_test_tick(const struct scene_interrupt_frame *frame);

#endif
