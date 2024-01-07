#ifndef QEMU_ARM_SPIDER_H
#define QEMU_ARM_SPIDER_H

#include "hw/sysbus.h"
#include "qom/object.h"
#include "hw/arm/boot.h"
#include "hw/intc/arm_gicv3.h"
#include "hw/cpu/cluster.h"
#include "hw/char/pl011.h"
#include "hw/char/serial.h"
#include "hw/intc/arm_gicv3_common.h"
#include "hw/pci-host/designware.h"

#define SPIDER_UART0_ADDR           0xD000307000ULL

#define TYPE_SPIDER "spider-soc"
#if 0
OBJECT_DECLARE_SIMPLE_TYPE(Spider, SPIDER)
#else
OBJECT_DECLARE_TYPE(Spider, SpiderClass, SPIDER)
#endif

#define SPIDER_UART0_IRQ_0          1   // GIC_SPI
#define SPIDER_PCIE_IRQ             2   // GIG_SPI - 34
#define SPIDER_PCI_INTA_IRQ         3
#define SPIDER_PCI_INTB_IRQ         4
#define SPIDER_PCI_INTC_IRQ         5
#define SPIDER_PCI_INTD_IRQ         6
//#define SPIDER_VIRTUAL_PMU_IRQ      7   // INTID23
//#define SPIDER_GIC_MAINT_IRQ        9   // INTID25
#define SPIDER_TIMER_NS_EL2_IRQ     10  // INTID26
#define SPIDER_TIMER_VIRT_IRQ       11  // INTID27
#define SPIDER_TIMER_S_EL1_IRQ      13  // INTID29
#define SPIDER_TIMER_NS_EL1_IRQ     14  // INTID30



#define SPIDER_NR_IRQS    96


#define SPIDER_GPRAM_ADDR           0xC000000000ULL
#define SPIDER_GPRAM_SIZE           (64*MiB)    // The real size is 4MB
#define SPIDER_ROM_ADDR             0xC004000000ULL
#define SPIDER_ROM_SIZE             (192*MiB)   // The real size is 128KB
#define SPIDER_APB_ADDR             0xD000000000ULL
#define SPIDER_APB_SIZE             0x0002000000ULL

#define MM_GIC_APU_DIST_MAIN        0xE000000000ULL
#define MM_GIC_APU_DIST_MAIN_SIZE   0x10000
#define MM_GIC_APU_ITS_0            0xE000040000ULL
#define MM_GIC_APU_ITS_0_SIZE       0x20000
#define MM_GIC_APU_REDIST_0         0xE000060000ULL
#define MM_GIC_APU_REDIST_0_SIZE    0x20000

#define MM_TOP_DDR                  0x0
#define MM_TOP_DDR_SIZE             ((512+256)*MiB)

typedef enum SpiderGICType {
    SPIDER_GIC_VERSION_MAX,
    SPIDER_GIC_VERSION_HOST,
    SPIDER_GIC_VERSION_2,
    SPIDER_GIC_VERSION_3,
    SPIDER_GIC_VERSION_4,
    SPIDE_GIC_VERSION_NOSEL,
} SpiderGICType;


#define SPIDER_GIC_VERSION          3

enum SpiderMemTypes {
    SPIDER_GPRAM,
    SPIDER_ROM,
    SPIDER_DRAM,
    SPIDER_PCIE_MMIO,
    SPIDER_PCIE_PIO,
    SPIDER_PCIE_ECAM,    
    SPIDER_HIGH_PCIE_MMIO,
};

// Todo: move all irqs to the enum
enum SpiderIrqMap {
    SPIDER_PCIE = SPIDER_PCIE_IRQ,
};

// According to convention should be change to SpiderState
struct Spider {
    MachineState parent;
    struct arm_boot_info bootinfo;
    int smp_cpus;
    void *fdt;
    int fdt_size;
    uint32_t clock_phandle;
    uint32_t gic_phandle;
    uint32_t msi_phandle;
    uint32_t iommu_phandle;
    int psci_conduit;
    MemMapEntry *memmap;
    bool highmem;
    bool highmem_ecam;
    bool highmem_mmio;
    //bool highmem_redists;
    const int *irqmap;
    DeviceState *gic;
    PCIBus *bus;
    char *pciehb_nodename;
    SpiderGICType gic_version;
    DesignwarePCIEHost pcie;
};

struct SpiderClass {
    MachineClass parent;
};

#endif /* QEMU_ARM_SPIDER_H */
