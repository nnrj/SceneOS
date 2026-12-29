#ifndef SCENE_JOINING_H
#define SCENE_JOINING_H

#include <text_run.h>

/* Bit 0 connects to the logical predecessor (right), bit 1 to the next. */
void contextual_forms(struct text_run *run);

#endif
