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
#include "hw/pci/pci.h"
#include "hw/irq.h"
#include "hw/boards.h"
#include "hw/block/flash.h"
#include "qemu/error-report.h"
#include "hw/arm/spider_soc.h"
#include "qom/object.h"

#ifdef OLD_SPIDER_IMPLEMENTATION
//#define VERSATILE_FLASH_ADDR 0x34000000
//#define VERSATILE_FLASH_SIZE (64 * 1024 * 1024)
//#define VERSATILE_FLASH_SECT_SIZE (256 * 1024)

/* Board init.  */
static struct arm_boot_info spider_binfo;
typedef struct spider_soc_memories_
{
    /* data */
    MemoryRegion    mem;
    const char *    name;
    uint64_t        add;
    uint64_t        size;
}spider_soc_memories;

spider_soc_memories soc_memories[] = {
    {.name = "SPIDER_GPRAM",   .add = 0xC000000000ULL, .size = 64 * MiB},   // The real size is 4MB
    {.name = "SPIDER_ROM",     .add = 0xC004000000ULL, .size = 192 * MiB}, // The real size is 128KB
    {.name = "SPIDER_DRAM",    .add = 0x0000000000ULL, .size = (512+256) * MiB},
};
#define ARRAY_LEN(x) (sizeof(x) / sizeof(x[0]))

#ifdef OLD_GIC_IMPLEMENTATION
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
#endif

//MemoryRegion spider_flash;
//#define FLASH_SIZE          (4 * MiB)
//#define FLASH_BASE_ADDRESS  0x00000000
static void spider_init_machine(MachineState *machine, int board_id)
{
    Object *cpuobj;
    ARMCPU *cpu;
    MemoryRegion *sysmem = get_system_memory();
    int n;
#ifdef OLD_GIC_IMPLEMENTATION
    Spider *sms = SPIDER(machine);
    //MachineClass *mc = MACHINE_GET_CLASS(machine);
#else
    DeviceState *dev;
    qemu_irq pic[32];
#endif
    //if (machine->ram_size > 0x10000000) {
    //    /* Device starting at address 0x10000000,
    //     * and memory cannot overlap with devices.
    //     * Refuse to run rather than behaving very confusingly.
    //     */
    //    error_report("spider-soc: memory size must not exceed 256MB");
    //    exit(1);
    //}

    cpuobj = object_new(machine->cpu_type);

    qdev_realize(DEVICE(cpuobj), NULL, &error_fatal);

    cpu = ARM_CPU(cpuobj);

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
#ifdef OLD_GIC_IMPLEMENTATION
    create_gic(sms);
    create_uart(sms, SPIDER_UART0_ADDR, sysmem, serial_hd(0));
#else
    // PrimeCell Vectored Interrupt Controller
    dev = sysbus_create_varargs("pl190", 0x10140000,
                                qdev_get_gpio_in(DEVICE(cpu), ARM_CPU_IRQ),
                                qdev_get_gpio_in(DEVICE(cpu), ARM_CPU_FIQ),
                                NULL);
    for (n = 0; n < 32; n++) {
        pic[n] = qdev_get_gpio_in(dev, n);
    }

    pl011_create(SPIDER_UART0_ADDR, pic[12], serial_hd(0));
    //serial_mm_init(sysmem, SPIDER_UART0_ADDR, 2, pic[12], 115200, serial_hd(0), DEVICE_NATIVE_ENDIAN);
#endif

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

#ifdef OLD_GIC_IMPLEMENTATION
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
#endif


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
#ifdef OLD_GIC_IMPLEMENTATION
    mc->max_cpus = 1;
    mc->default_cpus = 1;
    mc->possible_cpu_arch_ids = spider_ref_possible_cpu_arch_ids;
    mc->cpu_index_to_instance_props = spider_ref_cpu_index_to_props;
    mc->get_default_cpu_node_id = spider_ref_get_default_cpu_node_id;
#endif
}

#else

static void spider_create_apu_cpus(Spider *s)
{
    Object *obj;

    object_initialize_child(OBJECT(s), "apu-cluster", &s->fpd.apu.cluster, TYPE_CPU_CLUSTER);
    qdev_prop_set_uint32(DEVICE(&s->fpd.apu.cluster), "cluster-id", 0);
    object_initialize_child(OBJECT(&s->fpd.apu.cluster), "apu-cpu[*]", &s->fpd.apu.cpu[0], ARM_CPU_TYPE_NAME("cortex-a53"));
    obj = OBJECT(&s->fpd.apu.cpu[0]);

    object_property_set_int(obj, "core-count", ARRAY_SIZE(s->fpd.apu.cpu), &error_abort);
    object_property_set_link(obj, "memory", OBJECT(&s->fpd.apu.mr), &error_abort);
    qdev_realize(DEVICE(obj), NULL, &error_fatal);


    qdev_realize(DEVICE(&s->fpd.apu.cluster), NULL, &error_fatal);
}

#ifdef UART_GIC_CONNECT
static void spider_create_apu_gic(Spider *s, qemu_irq *pic)
{
    static const uint64_t addrs[] = {
        MM_GIC_APU_DIST_MAIN,
        MM_GIC_APU_REDIST_0
    };
    SysBusDevice *gicbusdev;
    DeviceState *gicdev;
    int nr_apu_cpus = ARRAY_SIZE(s->fpd.apu.cpu);
    int i;

    object_initialize_child(OBJECT(s), "apu-gic", &s->fpd.apu.gic,
                            gicv3_class_name());
    gicbusdev = SYS_BUS_DEVICE(&s->fpd.apu.gic);
    gicdev = DEVICE(&s->fpd.apu.gic);
    qdev_prop_set_uint32(gicdev, "revision", 3);
    qdev_prop_set_uint32(gicdev, "num-cpu", nr_apu_cpus);
    qdev_prop_set_uint32(gicdev, "num-irq", SPIDER_NR_IRQS + 32);
    qdev_prop_set_uint32(gicdev, "len-redist-region-count", 1);
    qdev_prop_set_uint32(gicdev, "redist-region-count[0]", nr_apu_cpus);
    qdev_prop_set_bit(gicdev, "has-security-extensions", true);

    sysbus_realize(SYS_BUS_DEVICE(&s->fpd.apu.gic), &error_fatal);

    for (i = 0; i < ARRAY_SIZE(addrs); i++) {
        MemoryRegion *mr;

        mr = sysbus_mmio_get_region(gicbusdev, i);
        memory_region_add_subregion(&s->fpd.apu.mr, addrs[i], mr);
    }

    for (i = 0; i < nr_apu_cpus; i++) {
        DeviceState *cpudev = DEVICE(&s->fpd.apu.cpu[i]);
        int ppibase = SPIDER_NR_IRQS + i * GIC_INTERNAL + GIC_NR_SGIS;
        qemu_irq maint_irq;
        int ti;
        /* Mapping from the output timer irq lines from the CPU to the
         * GIC PPI inputs.
         */
        const int timer_irq[] = {
            [GTIMER_PHYS] = SPIDER_TIMER_NS_EL1_IRQ,
            [GTIMER_VIRT] = SPIDER_TIMER_VIRT_IRQ,
            [GTIMER_HYP]  = SPIDER_TIMER_NS_EL2_IRQ,
            [GTIMER_SEC]  = SPIDER_TIMER_S_EL1_IRQ,
        };

        for (ti = 0; ti < ARRAY_SIZE(timer_irq); ti++) {
            qdev_connect_gpio_out(cpudev, ti,
                                  qdev_get_gpio_in(gicdev,
                                                   ppibase + timer_irq[ti]));
        }
        maint_irq = qdev_get_gpio_in(gicdev,
                                        ppibase + SPIDER_GIC_MAINT_IRQ);
        qdev_connect_gpio_out_named(cpudev, "gicv3-maintenance-interrupt",
                                    0, maint_irq);
        sysbus_connect_irq(gicbusdev, i, qdev_get_gpio_in(cpudev, ARM_CPU_IRQ));
        sysbus_connect_irq(gicbusdev, i + nr_apu_cpus,
                           qdev_get_gpio_in(cpudev, ARM_CPU_FIQ));
        sysbus_connect_irq(gicbusdev, i + 2 * nr_apu_cpus,
                           qdev_get_gpio_in(cpudev, ARM_CPU_VIRQ));
        sysbus_connect_irq(gicbusdev, i + 3 * nr_apu_cpus,
                           qdev_get_gpio_in(cpudev, ARM_CPU_VFIQ));
    }

    for (i = 0; i < SPIDER_NR_IRQS; i++) {
        pic[i] = qdev_get_gpio_in(gicdev, i);
    }
}

static void spider_create_uarts(Spider *s, qemu_irq *pic)
{
    DeviceState *dev;
    MemoryRegion *mr;

    object_initialize_child(OBJECT(s), "uart0", &s->lpd.iou.uart, TYPE_PL011);
    dev = DEVICE(&s->lpd.iou.uart);
    qdev_prop_set_chr(dev, "chardev", serial_hd(0));
    sysbus_realize(SYS_BUS_DEVICE(dev), &error_fatal);

    mr = sysbus_mmio_get_region(SYS_BUS_DEVICE(dev), 0);
    memory_region_add_subregion(&s->mr_ps, SPIDER_UART0_ADDR, mr);

    sysbus_connect_irq(SYS_BUS_DEVICE(dev), 0, pic[SPIDER_UART0_IRQ_0]);
}
#endif

static void spider_realize(DeviceState *dev, Error **errp)
{
    Spider *s = SPIDER(dev);
    qemu_irq pic[SPIDER_NR_IRQS];
    spider_create_apu_cpus(s);
#ifdef UART_GIC_CONNECT
    spider_create_apu_gic(s,pic);
    spider_create_uarts(s,pic);
#else
    // PrimeCell Vectored Interrupt Controller
    DeviceState *cpudev = DEVICE(&s->fpd.apu.cpu[0]);
    dev = sysbus_create_varargs("pl190", 0x10140000,
                                qdev_get_gpio_in(cpudev, ARM_CPU_IRQ),
                                qdev_get_gpio_in(cpudev, ARM_CPU_FIQ),
                                NULL);
    for (int n = 0; n < 32; n++) {
        pic[n] = qdev_get_gpio_in(dev, n);
    }
    pl011_create(SPIDER_UART0_ADDR, pic[12], serial_hd(0));
#endif

    /* Create the On Chip Memory (GPRAM).  */
    memory_region_init_ram(&s->lpd.mr_gpram, OBJECT(s), "gpram", SPIDER_GPRAM_SIZE, &error_fatal);
    memory_region_add_subregion_overlap(&s->mr_ps, SPIDER_GPRAM_ADDR, &s->lpd.mr_gpram, 0);
    /* Create the On Chip Memory (ROM).  */
    memory_region_init_ram(&s->lpd.mr_bootrom, OBJECT(s), "bootrom", SPIDER_ROM_SIZE, &error_fatal);
    memory_region_add_subregion_overlap(&s->mr_ps, SPIDER_ROM_ADDR, &s->lpd.mr_bootrom, 0);

    /* Create the APB space.  */
    //memory_region_init_ram(&s->lpd.mr_apb, OBJECT(s), "apb", SPIDER_APB_SIZE, &error_fatal);
    memory_region_add_subregion_overlap(&s->mr_ps, SPIDER_APB_ADDR, &s->lpd.mr_apb, 0);

    /* Create the DDR space.  */
    memory_region_init_ram(&s->lpd.mr_dram, OBJECT(s), "dram", MM_TOP_DDR_SIZE, &error_fatal);
    memory_region_add_subregion_overlap(&s->mr_ps, MM_TOP_DDR, &s->lpd.mr_dram, 0);

    /* Create the GIC space.  */
    memory_region_init_ram(&s->lpd.mr_gic, OBJECT(s), "gic", MM_GIC_APU_DIST_MAIN_SIZE+MM_GIC_APU_REDIST_0_SIZE, &error_fatal);
    memory_region_add_subregion_overlap(&s->mr_ps, MM_GIC_APU_DIST_MAIN, &s->lpd.mr_gic, 0);

    memory_region_add_subregion_overlap(&s->fpd.apu.mr, 0, &s->mr_ps, 0);

}

static void spider_init(Object *obj)
{
    Spider *s = SPIDER(obj);

    memory_region_init(&s->fpd.apu.mr, obj, "mr-apu", UINT64_MAX);
//    memory_region_init(&s->lpd.rpu.mr, obj, "mr-rpu", UINT64_MAX);
    memory_region_init(&s->mr_ps, obj, "mr-ps-switch", UINT64_MAX);
//    memory_region_init_alias(&s->lpd.rpu.mr_ps_alias, OBJECT(s),
//                             "mr-rpu-ps-alias", &s->mr_ps, 0, UINT64_MAX);
}

static Property spider_properties[] = {
    DEFINE_PROP_LINK("ddr", Spider, cfg.mr_ddr, TYPE_MEMORY_REGION,
                     MemoryRegion *),
    DEFINE_PROP_END_OF_LIST()
};

static void spider_class_init(ObjectClass *klass, void *data)
{
    DeviceClass *dc = DEVICE_CLASS(klass);

    dc->realize = spider_realize;
    device_class_set_props(dc, spider_properties);
}
#endif

static const TypeInfo spider_info = {
#ifdef OLD_SPIDER_IMPLEMENTATION
    .name = MACHINE_TYPE_NAME("spider-soc"),
    .parent = TYPE_MACHINE,
#ifdef OLD_GIC_IMPLEMENTATION
    .instance_size = sizeof(Spider),
#endif
#else
    .name = TYPE_SPIDER,
    .parent = TYPE_SYS_BUS_DEVICE,
    .instance_size = sizeof(Spider),
    .instance_init = spider_init,
#endif
    .class_init = spider_class_init,
};

static void spider_register_types(void)
{
    type_register_static(&spider_info);
}

type_init(spider_register_types)

