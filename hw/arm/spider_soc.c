/*
 * ARM Versatile Platform/Application Baseboard System emulation.
 *
 * Copyright (c) 2005-2007 CodeSourcery.
 * Written by Paul Brook
 *
 * This code is licensed under the GPL.
 */

#include "qemu/osdep.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "cpu.h"
#include "migration/vmstate.h"
#include "hw/arm/boot.h"
#include "kvm_arm.h"
#include "sysemu/sysemu.h"
#include "net/net.h"
#include "sysemu/device_tree.h"
#include "hw/pci/pci.h"
#include "hw/irq.h"
#include "hw/boards.h"
#include "hw/block/flash.h"
#include "qemu/error-report.h"
#include "hw/arm/fdt.h"
#include "hw/arm/spider_soc.h"
#include "qom/object.h"
// This should be changed
#include "hw/pci-host/gpex.h"

// From linker.h
// APB_BASE_ADDRESS    0xD000000000
// From base_addresses.h
// Base is 0x40000000000
// #define PCIE_RP_PHY_PCIE_RP_PHY_DUMMY_REGFILE_BASE_ADDR  0x40000600000  //pcie_rp_phy.pcie_rp_phy_dummy_regfile
//#define APB_ADR(x) ((x) - 0x40000000000 + 0xD000000000)
//#define PCIE_BASE APB_ADR(0x40000198000)
#define PCIE_BASE  0xE040000000

/* Board init.  */
static struct arm_boot_info spider_binfo;
typedef struct spider_soc_memories_
{
    /* data */
    MemoryRegion    mem;
    const char *    name;
    uint64_t        add;
    uint64_t        size;
} spider_soc_memories;

// Keep the enum SpiderMemTypes up to date.
static spider_soc_memories soc_memories[] = {
    {.name = "SPIDER_GPRAM",   .add = SPIDER_GPRAM_ADDR,    .size = SPIDER_GPRAM_SIZE},
    {.name = "SPIDER_ROM",     .add = SPIDER_ROM_ADDR,      .size = SPIDER_ROM_SIZE},
    {.name = "SPIDER_DRAM",    .add = MM_TOP_DDR,           .size = MM_TOP_DDR_SIZE},
};
#define ARRAY_LEN(x) (sizeof(x) / sizeof(x[0]))

static MemMapEntry base_memmap[] = {
    [SPIDER_GPRAM]              = {SPIDER_GPRAM_ADDR, SPIDER_GPRAM_SIZE},
    [SPIDER_ROM]                = {SPIDER_ROM_ADDR,   SPIDER_ROM_SIZE},
    [SPIDER_DRAM]               = {MM_TOP_DDR,        MM_TOP_DDR_SIZE},
    // Taken from virt.c change to somthing sensible
#if 1
    /*                              PCIE_BASE  0xE040000000 */
    [SPIDER_PCIE_MMIO]          = { PCIE_BASE + 0x10000000, 0x2eff0000 },
    [SPIDER_PCIE_PIO]           = { PCIE_BASE + 0x3eff0000, 0x00010000 },
    [SPIDER_PCIE_ECAM]          = { PCIE_BASE + 0x3f000000, 0x01000000 },
    [SPIDER_HIGH_PCIE_MMIO]     = { 0x0, 512 * GiB },
#else
    [SPIDER_PCIE_MMIO]          = { PCIE_BASE,          0x1000 },
    [SPIDER_PCIE_PIO]           = { PCIE_BASE + 0x1000, 0x1000 },
    [SPIDER_PCIE_ECAM]          = { PCIE_BASE + 0x2000, 0x1000 },
    [SPIDER_HIGH_PCIE_MMIO]     = { 0x0, 512 * GiB },
#endif
};

static void create_gic(Spider *sms)
{
    unsigned int smp_cpus = 1; //MACHINE(sms)->smp.cpus;
    SysBusDevice *gicbusdev;
    const char *gictype;
    uint32_t /*redist0_capacity,*/ redist0_count;
    int i;

    gictype = gicv3_class_name();

    sms->gic = qdev_new(gictype);
    qdev_prop_set_uint32(sms->gic, "revision", 3);
    qdev_prop_set_uint32(sms->gic, "num-cpu", smp_cpus);
    /*
     * Note that the num-irq property counts both internal and external
     * interrupts; there are always 32 of the former (mandated by GIC spec).
     */
    qdev_prop_set_uint32(sms->gic, "num-irq", SPIDER_NR_IRQS + 32);
    qdev_prop_set_bit(sms->gic, "has-security-extensions", true);
    // Needed for ITS
    object_property_set_link(OBJECT(sms->gic), "sysmem", OBJECT(get_system_memory()), &error_fatal);
    qdev_prop_set_bit(sms->gic, "has-lpi", true);
    /////////////////////////////////////////////

    //redist0_capacity = sbsa_ref_memmap[SBSA_GIC_REDIST].size / GICV3_REDIST_SIZE;
    redist0_count = 1; // MIN(smp_cpus, redist0_capacity);

    qdev_prop_set_uint32(sms->gic, "len-redist-region-count", 1);
    qdev_prop_set_uint32(sms->gic, "redist-region-count[0]", redist0_count);

    gicbusdev = SYS_BUS_DEVICE(sms->gic);
    sysbus_realize_and_unref(gicbusdev, &error_fatal);
    sysbus_mmio_map(gicbusdev, 0, MM_GIC_APU_DIST_MAIN);
    sysbus_mmio_map(gicbusdev, 1, MM_GIC_APU_REDIST_0);

    /*
     * Wire the outputs from each CPU's generic timer and the GICv3
     * maintenance interrupt signal to the appropriate GIC PPI inputs,
     * and the GIC's IRQ/FIQ/VIRQ/VFIQ interrupt outputs to the CPU's inputs.
     */
    for (i = 0; i < smp_cpus; i++) {
        DeviceState *cpudev = DEVICE(qemu_get_cpu(i));
        int ppibase = SPIDER_NR_IRQS + i * GIC_INTERNAL + GIC_NR_SGIS;
        int irq;
        /*
         * Mapping from the output timer irq lines from the CPU to the
         * GIC PPI inputs used for this board.
         */
        const int timer_irq[] = {
            [GTIMER_PHYS] = SPIDER_TIMER_NS_EL1_IRQ,
            [GTIMER_VIRT] = SPIDER_TIMER_VIRT_IRQ,
            [GTIMER_HYP]  = SPIDER_TIMER_NS_EL2_IRQ,
            [GTIMER_SEC]  = SPIDER_TIMER_S_EL1_IRQ,
        };

        for (irq = 0; irq < ARRAY_SIZE(timer_irq); irq++) {
            qdev_connect_gpio_out(cpudev, irq,
                                  qdev_get_gpio_in(sms->gic,
                                                   ppibase + timer_irq[irq]));
        }

        qdev_connect_gpio_out_named(cpudev, "gicv3-maintenance-interrupt", 0,
                                    qdev_get_gpio_in(sms->gic, ppibase
                                                     + SPIDER_GIC_MAINT_IRQ));
        qdev_connect_gpio_out_named(cpudev, "pmu-interrupt", 0,
                                    qdev_get_gpio_in(sms->gic, ppibase
                                                     + SPIDER_VIRTUAL_PMU_IRQ));

        sysbus_connect_irq(gicbusdev, i,                qdev_get_gpio_in(cpudev, ARM_CPU_IRQ));
        sysbus_connect_irq(gicbusdev, i +     smp_cpus, qdev_get_gpio_in(cpudev, ARM_CPU_FIQ));
        sysbus_connect_irq(gicbusdev, i + 2 * smp_cpus, qdev_get_gpio_in(cpudev, ARM_CPU_VIRQ));
        sysbus_connect_irq(gicbusdev, i + 3 * smp_cpus, qdev_get_gpio_in(cpudev, ARM_CPU_VFIQ));
    }
    // Create ITS:
    DeviceState *dev = qdev_new("arm-gicv3-its");
    object_property_set_link(OBJECT(dev), "parent-gicv3", OBJECT(sms->gic),&error_abort);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 0, MM_GIC_APU_ITS_0);
}

static void create_uart(const Spider *sms, hwaddr base,
                        MemoryRegion *mem, Chardev *chr)
{
    int irq = SPIDER_UART0_IRQ_0;
    DeviceState *dev = qdev_new(TYPE_PL011);
    SysBusDevice *s = SYS_BUS_DEVICE(dev);

    qdev_prop_set_chr(dev, "chardev", chr);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);
    memory_region_add_subregion(mem, base,
                                sysbus_mmio_get_region(s, 0));
    sysbus_connect_irq(s, 0, qdev_get_gpio_in(sms->gic, irq));
}

static void create_pcie(Spider *sms)
{
    hwaddr base_mmio = sms->memmap[SPIDER_PCIE_MMIO].base;
    hwaddr size_mmio = sms->memmap[SPIDER_PCIE_MMIO].size;
    hwaddr base_mmio_high = sms->memmap[SPIDER_HIGH_PCIE_MMIO].base;
    hwaddr size_mmio_high = sms->memmap[SPIDER_HIGH_PCIE_MMIO].size;
    hwaddr base_pio = sms->memmap[SPIDER_PCIE_PIO].base;
    //hwaddr size_pio = sms->memmap[SPIDER_PCIE_PIO].size;
    hwaddr base_ecam, size_ecam;
    //hwaddr base = base_mmio;
    //int nr_pcie_buses;
    //int irq = sms->irqmap[SPIDER_PCIE];
    int irq = SPIDER_PCIE_IRQ; // TODO: do somthing sensible
    MemoryRegion *mmio_alias;
    MemoryRegion *mmio_reg;
    MemoryRegion *ecam_alias;
    MemoryRegion *ecam_reg;
    DeviceState *dev;
    //char *nodename;
    int i /*, ecam_id*/;
    PCIHostState *pci;
    //MachineState *ms = MACHINE(sms);

    dev = qdev_new(TYPE_GPEX_HOST);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(dev), &error_fatal);

    //ecam_id = VIRT_ECAM_ID(sms->highmem_ecam);
    //base_ecam = sms->memmap[ecam_id].base;
    //size_ecam = sms->memmap[ecam_id].size;
    //ecam_id = VIRT_ECAM_ID(sms->highmem_ecam);
    base_ecam = sms->memmap[SPIDER_PCIE_ECAM].base;
    size_ecam = sms->memmap[SPIDER_PCIE_ECAM].size;
    //nr_pcie_buses = size_ecam / PCIE_MMCFG_SIZE_MIN;
    /* Map only the first size_ecam bytes of ECAM space */
    ecam_alias = g_new0(MemoryRegion, 1);
    ecam_reg = sysbus_mmio_get_region(SYS_BUS_DEVICE(dev), 0);
    memory_region_init_alias(ecam_alias, OBJECT(dev), "pcie-ecam",
                             ecam_reg, 0, size_ecam);
    memory_region_add_subregion(get_system_memory(), base_ecam, ecam_alias);

    /* Map the MMIO window into system address space so as to expose
     * the section of PCI MMIO space which starts at the same base address
     * (ie 1:1 mapping for that part of PCI MMIO space visible through
     * the window).
     */
    mmio_alias = g_new0(MemoryRegion, 1);
    mmio_reg = sysbus_mmio_get_region(SYS_BUS_DEVICE(dev), 1);
    memory_region_init_alias(mmio_alias, OBJECT(dev), "pcie-mmio",
                             mmio_reg, base_mmio, size_mmio);
    memory_region_add_subregion(get_system_memory(), base_mmio, mmio_alias);

    if (sms->highmem_mmio) {
        /* Map high MMIO space */
        MemoryRegion *high_mmio_alias = g_new0(MemoryRegion, 1);

        memory_region_init_alias(high_mmio_alias, OBJECT(dev), "pcie-mmio-high",
                                 mmio_reg, base_mmio_high, size_mmio_high);
        memory_region_add_subregion(get_system_memory(), base_mmio_high,
                                    high_mmio_alias);
    }

    /* Map IO port space */
    sysbus_mmio_map(SYS_BUS_DEVICE(dev), 2, base_pio);

    for (i = 0; i < GPEX_NUM_IRQS; i++) {
        sysbus_connect_irq(SYS_BUS_DEVICE(dev), i,
                           qdev_get_gpio_in(sms->gic, irq + i));
        gpex_set_irq_num(GPEX_HOST(dev), i, irq + i);
    }

    pci = PCI_HOST_BRIDGE(dev);
    //pci->bypass_iommu = sms->default_bus_bypass_iommu;
    pci->bypass_iommu = true;
    sms->bus = pci->bus;
}

//MemoryRegion spider_flash;
//#define FLASH_SIZE          (4 * MiB)
//#define FLASH_BASE_ADDRESS  0x00000000
static void spider_init_machine(MachineState *machine, int board_id)
{
    Object *cpuobj;
    ARMCPU *cpu;
    MemoryRegion *sysmem = get_system_memory();
    int n;

    Spider *sms = SPIDER(machine);

    cpuobj = object_new(machine->cpu_type);

    qdev_realize(DEVICE(cpuobj), NULL, &error_fatal);

    cpu = ARM_CPU(cpuobj);

    /* High memory is enabled by default */
    sms->highmem = true;
    // See create_gic
    sms->gic_version = SPIDER_GIC_VERSION_3;

    sms->highmem_ecam = false;
    sms->highmem_mmio = false;
    //sms->highmem_redists = true;

    sms->memmap = base_memmap;
//    memory_region_init_rom(&spider_flash, OBJECT(machine), "SPIDER.flash",
//                           FLASH_SIZE, &error_fatal);
//    memory_region_add_subregion(sysmem, FLASH_BASE_ADDRESS, &spider_flash);

    /* ??? RAM should repeat to fill physical memory space.  */
    /* SDRAM at address 0xd000000000.  */
    //memory_region_add_subregion(sysmem, 0xd000000000, machine->ram);
    for (n = 0; n < ARRAY_LEN(soc_memories); n++)
    {
            memory_region_init_ram(&soc_memories[n].mem, OBJECT(machine), soc_memories[n].name,
                            soc_memories[n].size, &error_abort);
            memory_region_add_subregion(sysmem, soc_memories[n].add,
                                &soc_memories[n].mem);
    }

    create_gic(sms);
    create_uart(sms, SPIDER_UART0_ADDR, sysmem, serial_hd(0));
    create_pcie(sms);

    /* Add PL031 Real Time Clock. */
    //sysbus_create_simple("pl031", 0x101e8000, pic[10]);

    /* Memory map for Versatile/PB:  */
    /* 0x10000000 System registers.  */
    /* 0x10001000 PCI controller config registers.  */
    /* 0x10002000 Serial bus interface.  */
    /*  0x10003000 Secondary interrupt controller.  */
    /* 0x10004000 AACI (audio).  */
    /*  0x10005000 MMCI0.  */
    /*  0x10006000 KMI0 (keyboard).  */
    /*  0x10007000 KMI1 (mouse).  */
    /* 0x10008000 Character LCD Interface.  */
    /*  0x10009000 UART3.  */
    /* 0x1000a000 Smart card 1.  */
    /*  0x1000b000 MMCI1.  */
    /*  0x10010000 Ethernet.  */
    /* 0x10020000 USB.  */
    /* 0x10100000 SSMC.  */
    /* 0x10110000 MPMC.  */
    /*  0x10120000 CLCD Controller.  */
    /*  0x10130000 DMA Controller.  */
    /*  0x10140000 Vectored interrupt controller.  */
    /* 0x101d0000 AHB Monitor Interface.  */
    /* 0x101e0000 System Controller.  */
    /* 0x101e1000 Watchdog Interface.  */
    /* 0x101e2000 Timer 0/1.  */
    /* 0x101e3000 Timer 2/3.  */
    /* 0x101e4000 GPIO port 0.  */
    /* 0x101e5000 GPIO port 1.  */
    /* 0x101e6000 GPIO port 2.  */
    /* 0x101e7000 GPIO port 3.  */
    /* 0x101e8000 RTC.  */
    /* 0x101f0000 Smart card 0.  */
    /*  0x101f1000 UART0.  */
    /*  0x101f2000 UART1.  */
    /*  0x101f3000 UART2.  */
    /* 0x101f4000 SSPI.  */
    /* 0x34000000 NOR Flash */

    //DriveInfo *dinfo = drive_get(IF_PFLASH, 0, 0);
    //if (!pflash_cfi01_register(VERSATILE_FLASH_ADDR, "spider.flash",
    //                      VERSATILE_FLASH_SIZE,
    //                      dinfo ? blk_by_legacy_dinfo(dinfo) : NULL,
    //                      VERSATILE_FLASH_SECT_SIZE,
    //                      4, 0x0089, 0x0018, 0x0000, 0x0, 0)) {
    //    fprintf(stderr, "qemu: Error registering flash memory.\n");
    //}

    spider_binfo.ram_size = machine->ram_size;
    spider_binfo.board_id = board_id;
    spider_binfo.secure_board_setup = true;
    spider_binfo.secure_boot = true;
    arm_load_kernel(cpu, machine, &spider_binfo);
}

static void spider_soc_init(MachineState *machine)
{
    spider_init_machine(machine, 0x183);
}

static uint64_t spider_ref_cpu_mp_affinity(Spider *sms, int idx)
{
    uint8_t clustersz = ARM_DEFAULT_CPUS_PER_CLUSTER;
    return arm_cpu_mp_affinity(idx, clustersz);
}

static const CPUArchIdList *spider_ref_possible_cpu_arch_ids(MachineState *ms)
{
    unsigned int max_cpus = ms->smp.max_cpus;
    Spider *sms = SPIDER(ms);
    int n;

    if (ms->possible_cpus) {
        assert(ms->possible_cpus->len == max_cpus);
        return ms->possible_cpus;
    }

    ms->possible_cpus = g_malloc0(sizeof(CPUArchIdList) +
                                  sizeof(CPUArchId) * max_cpus);
    ms->possible_cpus->len = max_cpus;
    for (n = 0; n < ms->possible_cpus->len; n++) {
        ms->possible_cpus->cpus[n].type = ms->cpu_type;
        ms->possible_cpus->cpus[n].arch_id =
            spider_ref_cpu_mp_affinity(sms, n);
        ms->possible_cpus->cpus[n].props.has_thread_id = true;
        ms->possible_cpus->cpus[n].props.thread_id = n;
    }
    return ms->possible_cpus;
}

static CpuInstanceProperties
spider_ref_cpu_index_to_props(MachineState *ms, unsigned cpu_index)
{
    MachineClass *mc = MACHINE_GET_CLASS(ms);
    const CPUArchIdList *possible_cpus = mc->possible_cpu_arch_ids(ms);

    assert(cpu_index < possible_cpus->len);
    return possible_cpus->cpus[cpu_index].props;
}

static int64_t
spider_ref_get_default_cpu_node_id(const MachineState *ms, int idx)
{
    return idx % ms->numa_state->num_nodes;
}



static void spider_class_init(ObjectClass *oc, void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Pliops Spider SoC Cortex-A53";
    mc->init = spider_soc_init;
    mc->block_default_type = IF_SCSI;
    mc->ignore_memory_transaction_failures = true;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-a53");
    mc->default_ram_size = 1 * GiB;
    mc->default_ram_id = "spider.ram";

    mc->max_cpus = 1;
    mc->default_cpus = 1;
    mc->possible_cpu_arch_ids = spider_ref_possible_cpu_arch_ids;
    mc->cpu_index_to_instance_props = spider_ref_cpu_index_to_props;
    mc->get_default_cpu_node_id = spider_ref_get_default_cpu_node_id;
}


static const TypeInfo spider_info = {
    .name = MACHINE_TYPE_NAME("spider-soc"),
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(Spider),
    .class_init = spider_class_init,
};

static void spider_register_types(void)
{
    type_register_static(&spider_info);
}

type_init(spider_register_types)

