#include <scene/arch.h>
#include <scene/irq.h>
#include <scene/serial.h>

#include <stdint.h>

enum {
    SCENE_COM1 = 0x3f8,
    SCENE_COM1_IRQ = 4,
    SCENE_DATA_READY = 1,
    SCENE_RECEIVE_ERRORS = 0x1e,
    SCENE_LINE_STATUS = 5,
    SCENE_TRANSMITTER_EMPTY = 0x20
};

static bool serial_available;
static scene_serial_listener receiver;

static inline void out8(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t in8(uint16_t port) {
    uint8_t value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

bool scene_serial_init(void) {
    out8(SCENE_COM1 + 1, 0x00);
    out8(SCENE_COM1 + 3, 0x80);
    out8(SCENE_COM1 + 0, 0x01);
    out8(SCENE_COM1 + 1, 0x00);
    out8(SCENE_COM1 + 3, 0x03);
    out8(SCENE_COM1 + 2, 0xc7);
    out8(SCENE_COM1 + 4, 0x0b);

    serial_available = (in8(SCENE_COM1 + SCENE_LINE_STATUS) != 0xff);
    return serial_available;
}

/* Reading LSR also acknowledges receive errors. Preserve them even when
 * the transmitter reads the register before the corresponding IRQ. */
static uint8_t line_status(void) {
    const uint8_t status = in8(SCENE_COM1 + SCENE_LINE_STATUS);
    if (receiver != 0 && (status & SCENE_RECEIVE_ERRORS) != 0) {
        receiver(-1);
    }
    return status;
}

static void serial_irq(uint32_t irq, void *context) {
    (void)irq;
    (void)context;
    for (unsigned i = 0; i < 256U; ++i) {
        const uint8_t status = line_status();
        if ((status & SCENE_DATA_READY) == 0 || status == 0xffU) {
            return;
        }
        const uint8_t byte = in8(SCENE_COM1);
        if ((status & SCENE_RECEIVE_ERRORS) == 0) {
            receiver(byte);
        }
    }
    /* Reassert an edge for a still full FIFO after the bounded drain. */
    out8(SCENE_COM1 + 1, 0);
    out8(SCENE_COM1 + 1, 5);
}

bool scene_serial_receive(scene_serial_listener listener) {
    const uint64_t state = scene_arch_interrupts_save();
    const bool enabled = serial_available && listener != 0 && receiver == 0 &&
        scene_irq_attach(SCENE_COM1_IRQ, serial_irq, 0);
    if (enabled) {
        receiver = listener;
        /* Discard firmware input, allow a FIFO burst or a character timeout. */
        out8(SCENE_COM1 + 2, 0xc3);
        out8(SCENE_COM1 + 1, 0x05);
    }
    scene_arch_interrupts_restore(state);
    return enabled;
}

void scene_serial_write_char(char value) {
    if (!serial_available) {
        return;
    }
    for (unsigned spin = 0; spin < 100000U; ++spin) {
        const uint64_t state = scene_arch_interrupts_save();
        const bool ready = (line_status() & SCENE_TRANSMITTER_EMPTY) != 0;
        if (ready) {
            out8(SCENE_COM1, (uint8_t)value);
        }
        scene_arch_interrupts_restore(state);
        if (ready) {
            return;
        }
        __asm__ volatile ("pause");
    }
}

void scene_serial_write(const char *text) {
    if (text == 0) {
        return;
    }

    while (*text != '\0') {
        if (*text == '\n') {
            scene_serial_write_char('\r');
        }
        scene_serial_write_char(*text);
        ++text;
    }
}

