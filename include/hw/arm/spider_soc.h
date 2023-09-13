#ifndef QEMU_ARM_SPIDER_H
#define QEMU_ARM_SPIDER_H

#include "hw/sysbus.h"
#include "qom/object.h"
#include "hw/arm/boot.h"
#include "hw/intc/arm_gicv3.h"
#include "hw/cpu/cluster.h"
#include "hw/char/pl011.h"
#include "hw/char/serial.h"

#define OLD_SPIDER_IMPLEMENTATION
#define OLD_GIC_IMPLEMENTATION
//#define UART_GIC_CONNECT

#define SPIDER_UART0_ADDR           0xD000307000ULL
//#define SPIDER_UART0_ADDR           0xD0001A0018ULL

#if 1 //ndef OLD_SPIDER_IMPLEMENTATION
#define TYPE_SPIDER "spider-soc"
OBJECT_DECLARE_SIMPLE_TYPE(Spider, SPIDER)
#define SPIDER_VIRTUAL_PMU_IRQ      7   // INTID23
#define SPIDER_GIC_MAINT_IRQ        9   // INTID25
#define SPIDER_TIMER_NS_EL2_IRQ     10  // INTID26
#define SPIDER_TIMER_VIRT_IRQ       11  // INTID27
#define SPIDER_TIMER_S_EL1_IRQ      13  // INTID29
#define SPIDER_TIMER_NS_EL1_IRQ     14  // INTID30

#define SPIDER_NR_IRQS    96

#define SPIDER_UART0_IRQ_0          1   // GIC_SPI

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
//#define MM_TOP_DDR_2                0x800000000ULL
//#define MM_TOP_DDR_2_SIZE           0x800000000ULL
//#define MM_TOP_DDR_3                0xc000000000ULL
//#define MM_TOP_DDR_3_SIZE           0x4000000000ULL
//#define MM_TOP_DDR_4                0x10000000000ULL
//#define MM_TOP_DDR_4_SIZE           0xb780000000ULL
struct Spider {
#ifdef OLD_SPIDER_IMPLEMENTATION
    MachineState parent;
    struct arm_boot_info bootinfo;
    int smp_cpus;
    void *fdt;
    int fdt_size;
    int psci_conduit;
    DeviceState *gic;
    //PFlashCFI01 *flash[2];
#else
    /*< private >*/
    SysBusDevice parent_obj;
    /*< public >*/
    struct {
        struct {
            MemoryRegion mr;
            CPUClusterState cluster;
            ARMCPU cpu[1];
            GICv3State gic;
        } apu;
    } fpd;

    MemoryRegion mr_ps;

    struct {
        /* 4 ranges to access DDR.  */
        MemoryRegion mr_ddr_ranges[4];
    } noc;

    struct {
        MemoryRegion mr_gpram;
        MemoryRegion mr_bootrom;
        MemoryRegion mr_apb;
        MemoryRegion mr_gic;
        MemoryRegion mr_dram;
        struct {
            PL011State uart;
        } iou;
    } lpd;

    struct {
        MemoryRegion *mr_ddr;
    } cfg;
#endif
};
#endif

#endif /* QEMU_ARM_SPIDER_H */
