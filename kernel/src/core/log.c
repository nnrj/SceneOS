#include <scene/arch.h>
#include <scene/log.h>
#include <scene/serial.h>
#include <scene/thread.h>

#include <stddef.h>

/* Keep each record intact across PIT switches, including multi-part numbers.
 * Early boot and fatal diagnostics already have exclusive access. */
static bool begin_record(void) {
    return scene_thread_current() != 0 && scene_arch_interrupts_enabled() &&
        scene_thread_preempt_disable();
}

static void end_record(bool guarded) {
    if (guarded) {
        (void)scene_thread_preempt_enable();
    }
}

static void write_digits(uint64_t value, uint32_t base) {
    static const char digits[] = "0123456789abcdef";
    char buffer[32];
    size_t count = 0;

    if (value == 0) {
        scene_serial_write_char('0');
        return;
    }

    while (value != 0 && count < sizeof(buffer)) {
        buffer[count] = digits[value % base];
        value /= base;
        ++count;
    }

    while (count != 0) {
        --count;
        scene_serial_write_char(buffer[count]);
    }
}

void scene_log_init(void) {
    (void)scene_serial_init();
}

void scene_log_write(const char *text) {
    const bool guarded = begin_record();
    scene_serial_write(text);
    end_record(guarded);
}

void scene_log_line(const char *text) {
    const bool guarded = begin_record();
    scene_serial_write(text);
    scene_serial_write("\n");
    end_record(guarded);
}

void scene_log_hex(const char *label, uint64_t value) {
    const bool guarded = begin_record();
    scene_serial_write(label);
    scene_serial_write("0x");
    write_digits(value, 16);
    scene_serial_write("\n");
    end_record(guarded);
}

void scene_log_u64(const char *label, uint64_t value) {
    const bool guarded = begin_record();
    scene_serial_write(label);
    write_digits(value, 10);
    scene_serial_write("\n");
    end_record(guarded);
}

_Noreturn void scene_panic(const char *reason) {
    (void)scene_arch_interrupts_save();
    scene_serial_write("\n[PANIC] ");
    scene_serial_write(reason);
    scene_serial_write("\n");
    scene_arch_halt_forever();
}

