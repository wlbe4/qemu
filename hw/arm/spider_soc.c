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
#include "sysemu/sysemu.h"
#include "hw/pci/pci.h"
#include "hw/irq.h"
#include "hw/boards.h"
#include "hw/block/flash.h"
#include "qemu/error-report.h"
#include "hw/char/pl011.h"
#include "hw/char/serial.h"
#include "qom/object.h"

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
    {.name = "SPIDER_GPRAM",   .add = 0xC000000000ULL, .size = 4 * MiB},
//    {.name = "SPIDER_ROM",     .add = 0xC004000000ULL, .size = 128 * KiB},
    {.name = "SPIDER_ROM",     .add = 0xC004000000ULL, .size = 4 * MiB},
    {.name = "SPIDER_DRAM",    .add = 0x0000000000ULL, .size = 1 * GiB},
};
#define ARRAY_LEN(x) (sizeof(x) / sizeof(x[0]))

//MemoryRegion spider_flash;
//#define FLASH_SIZE          (4 * MiB)
//#define FLASH_BASE_ADDRESS  0x00000000
static void spider_init(MachineState *machine, int board_id)
{
    Object *cpuobj;
    ARMCPU *cpu;
    MemoryRegion *sysmem = get_system_memory();
    qemu_irq pic[32];
    DeviceState *dev;
    int n;

    if (machine->ram_size > 0x10000000) {
        /* Device starting at address 0x10000000,
         * and memory cannot overlap with devices.
         * Refuse to run rather than behaving very confusingly.
         */
        error_report("spider-soc: memory size must not exceed 256MB");
        exit(1);
    }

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
    // PrimeCell Vectored Interrupt Controller
    dev = sysbus_create_varargs("pl190", 0x10140000,
                                qdev_get_gpio_in(DEVICE(cpu), ARM_CPU_IRQ),
                                qdev_get_gpio_in(DEVICE(cpu), ARM_CPU_FIQ),
                                NULL);
    for (n = 0; n < 32; n++) {
        pic[n] = qdev_get_gpio_in(dev, n);
    }

    pl011_create(0xD000307000, pic[12], serial_hd(0));
    //serial_mm_init(sysmem, 0xD000307000, 2, pic[12], 115200, serial_hd(0), DEVICE_NATIVE_ENDIAN);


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
    spider_init(machine, 0x183);
}

static void spider_class_init(ObjectClass *oc, void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Pliops Spider SoC Cortex-A53";
    mc->init = spider_soc_init;
    mc->block_default_type = IF_SCSI;
    mc->ignore_memory_transaction_failures = true;
    mc->default_cpu_type = ARM_CPU_TYPE_NAME("cortex-a53");
    mc->default_ram_id = "spider.ram";
}

static const TypeInfo spider_type = {
    .name = MACHINE_TYPE_NAME("spider-soc"),
    .parent = TYPE_MACHINE,
    .class_init = spider_class_init,
};

static void spider_machine_init(void)
{
    type_register_static(&spider_type);
}

type_init(spider_machine_init)

