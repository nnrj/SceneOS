#ifndef SCENE_USB_H
#define SCENE_USB_H

#include <stdbool.h>

/* Called once from BSP bootstrap with scheduling enabled. */
bool scene_usb_start(void);
/* Reap a terminated controller worker from BSP bootstrap. */
void scene_usb_collect(void);

#endif
