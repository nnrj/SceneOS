#ifndef SCENE_TEST_PCI_H
#define SCENE_TEST_PCI_H

#include <scene/boot.h>
#include <scene/pci.h>

bool scene_test_pci(const struct scene_boot_info *boot);
bool scene_test_usb(const struct scene_pci_function *pci, bool msix);

#endif
