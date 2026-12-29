#include <scene.h>
#include <string.h>

static const char *description(const struct scene_pci_info *d) {
    switch ((unsigned)d->class_code << 8 | d->subclass) {
        case 0x0101: return "IDE controller";
        case 0x0106: return d->interface == 1 ? "SATA AHCI" : "SATA controller";
        case 0x0108: return d->interface == 2 ? "NVMe" : "Nonvolatile storage";
        case 0x0200: return "Ethernet";
        case 0x0300: return "VGA";
        case 0x0302: return "3D controller";
        case 0x0380: return d->vendor == 0x1af4 && d->device == 0x1050 ? "virtio-gpu" : "Display";
        case 0x0401: return "Audio controller";
        case 0x0403: return "HD audio";
        case 0x0600: return "Host bridge";
        case 0x0601: return "ISA bridge";
        case 0x0604: return "PCI bridge";
        case 0x0c03: return d->interface == 0x30 ? "USB xHCI" :
            d->interface == 0x20 ? "USB EHCI" : "USB controller";
        case 0x0c05: return "SMBus";
        default: return "Other";
    }
}

static void hex(char *out, unsigned n, unsigned value) {
    while (n) {
        out[--n] = "0123456789abcdef"[value & 15U];
        value >>= 4;
    }
}

int main(int argc, char **argv) {
    (void)argv;
    if (argc != 1) {
        puts("usage  lspci");
        return 2;
    }
    for (size_t i = 0;; ++i) {
        struct scene_pci_info d;
        const int result = pci_info(i, &d);
        if (result < 0) {
            puts("lspci: cannot read PCI inventory");
            return 1;
        }
        if (!result) {
            return 0;
        }
        char line[80] = "0000:00:00.0 0000:0000 000000 ";
        hex(line, 4, d.segment);
        hex(line + 5, 2, d.bus);
        hex(line + 8, 2, d.slot);
        hex(line + 11, 1, d.function);
        hex(line + 13, 4, d.vendor);
        hex(line + 18, 4, d.device);
        hex(line + 23, 2, d.class_code);
        hex(line + 25, 2, d.subclass);
        hex(line + 27, 2, d.interface);
        const char *name = description(&d);
        memcpy(line + 30, name, strlen(name) + 1U);
        if (puts(line) != 0) {
            return 1;
        }
    }
}
