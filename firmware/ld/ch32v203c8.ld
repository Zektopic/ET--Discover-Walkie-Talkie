/* 64 KB flash (last 4 KB hold the settings), 20 KB RAM */
ENTRY(_start)
MEMORY {
    FLASH (rx) : ORIGIN = 0x00000000, LENGTH = 60K
    RAM (rwx)  : ORIGIN = 0x20000000, LENGTH = 20K
}
_estack = ORIGIN(RAM) + LENGTH(RAM);
SECTIONS {
    .init : { KEEP(*(.init)) . = ALIGN(64); KEEP(*(.vector)) } > FLASH
    .text : { *(.text*) *(.rodata*) *(.srodata*) . = ALIGN(4); } > FLASH
    .data : {
        _sdata = .;
        *(.data*)
        . = ALIGN(8);
        PROVIDE(__global_pointer$ = . + 0x800);
        *(.sdata*)
        . = ALIGN(4);
        _edata = .;
    } > RAM AT > FLASH
    _sidata = LOADADDR(.data);
    .bss (NOLOAD) : { _sbss = .; *(.sbss*) *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > RAM
    ASSERT(_estack - _ebss >= 2048, "less than 2 KB left for the stack")
}
