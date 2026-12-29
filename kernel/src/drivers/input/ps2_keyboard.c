#include "ps2_keyboard_protocol.h"

#include <scene/arch.h>
#include <scene/irq.h>
#include <scene/ps2_controller.h>
#include <scene/ps2_keyboard.h>
#include <scene/timer.h>

#define SCENE_PS2_KEYBOARD_ENABLE_SCANNING 0xf4U
#define SCENE_PS2_KEYBOARD_IRQ 1U

static struct scene_ps2_key_decoder decoder;
static struct scene_ps2_led_state leds;
static volatile uint64_t received_scancodes;
static bool initialized;

void scene_ps2_keyboard_service(void) {
    if (initialized) {
        const uint64_t state = scene_arch_interrupts_save();
        scene_ps2_led_step(&leds, decoder.keys.locks, scene_timer_ticks(), scene_ps2_try_write_keyboard);
        scene_arch_interrupts_restore(state);
    }
}

bool scene_ps2_keyboard_leds(uint8_t *mask) {
    const uint64_t state = scene_arch_interrupts_save();
    const bool ok = initialized && mask && leds.phase == LED_IDLE && leds.acknowledged == decoder.keys.locks;
    if (ok) {
        *mask = leds.acknowledged;
    }
    scene_arch_interrupts_restore(state);
    return ok;
}

static void handle_scancode(uint8_t scancode) {
    if (scene_ps2_led_reply(&leds, scancode, scene_timer_ticks())) {
        return;
    }
    ++received_scancodes;
    struct scene_key_event events[2];
    const size_t count = scene_ps2_decode_key(&decoder, scancode, events);
    for (size_t i = 0; i < count; ++i) {
        (void)scene_input_push_key(&events[i]);
    }
}

static void keyboard_irq(uint32_t irq, void *context) {
    (void)irq;
    (void)context;
    for (size_t count = 0; count < 16U; ++count) {
        const uint8_t status = scene_ps2_status();
        if ((status & SCENE_PS2_STATUS_OUTPUT_FULL) == 0 ||
            (status & SCENE_PS2_STATUS_AUXILIARY) != 0) {
            return;
        }
        handle_scancode(scene_ps2_read_data());
    }
}

bool scene_ps2_keyboard_init(void) {
    if (initialized || scene_arch_interrupts_enabled() ||
        !scene_ps2_device_command(SCENE_PS2_DEVICE_KEYBOARD, SCENE_PS2_KEYBOARD_ENABLE_SCANNING) ||
        !scene_irq_attach(SCENE_PS2_KEYBOARD_IRQ, keyboard_irq, 0)) {
        return false;
    }
    /* Firmware may have left a lock lamp on. Synchronize once after boot. */
    leds.acknowledged = UINT8_MAX;
    initialized = true;
    return true;
}

uint64_t scene_ps2_keyboard_scancodes(void) {
    return received_scancodes;
}
