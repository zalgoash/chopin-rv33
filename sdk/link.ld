ENTRY(_start)

MEMORY {
    TCM (rwx) : ORIGIN = 0x00000000, LENGTH = 0x180000
}

SECTIONS {
    .init 0x00000000 : {
        KEEP(*(.init))
    } > TCM

    .mbox 0x00000100 (NOLOAD) : {
        *(.mbox)
    } > TCM

    .rpcbuf 0x00000200 (NOLOAD) : {
        *(.rpcbuf)
    } > TCM

    .text 0x00001000 : {
        *(.text*)
        *(.rodata*)
    } > TCM

    .data : {
        *(.data*)
        . = ALIGN(4);
    } > TCM

    __global_pointer$ = . + 0x800;

    .bss : {
        bssStart = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        bssEnd = .;
    } > TCM
}
