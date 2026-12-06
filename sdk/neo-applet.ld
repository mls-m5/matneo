/* Linker script for Neo SmartApplets built with a stock m68k gcc
 * (-m68000 -msep-data). See docs/applet-sdk.md.
 *
 * Flash image (linked at 0, the OS calls it wherever it lies in flash):
 *   header (0x94 bytes), code, read-only data, the initial RAM image, then
 *   tools/neo_applet_pack.py appends the fixup table and the CAFEFEED footer.
 * Applet RAM (linked at 0x80000000, the OS passes its base in A5):
 *   GOT (A5 points at it, -msep-data addresses globals through it), data, bss.
 * crt0.S copies the RAM image to A5 on MSG_INIT, clears bss and rebases the
 * GOT and the fixups: values with bit 31 set are RAM addresses (+ A5 -
 * 0x80000000), the others flash offsets (+ the applet's flash address).
 */
OUTPUT_FORMAT(elf32-m68k)
ENTRY(_neo_entry)

MEMORY
{
    rom (rx) : ORIGIN = 0, LENGTH = 4M
    ram (rw) : ORIGIN = 0x80000000, LENGTH = 1M
}

SECTIONS
{
    .neo.header : {
        KEEP(*(.neo.header))
    } > rom

    .text : {
        KEEP(*(.text._neo_entry))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(4);
    } > rom

    .got : {
        _GLOBAL_OFFSET_TABLE_ = .;
        *(.got.plt) *(.igot.plt) *(.got) *(.igot)
    } > ram AT > rom

    .data : {
        *(.data .data.*)
        . = ALIGN(4);
    } > ram AT > rom

    .bss (NOLOAD) : {
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(4);
    } > ram

    _neo_image_offset = LOADADDR(.got);
    _neo_image_size = SIZEOF(.got) + SIZEOF(.data);
    _neo_got_size = SIZEOF(.got);
    _neo_bss_offset = ADDR(.bss) - ORIGIN(ram);
    _neo_bss_size = SIZEOF(.bss);
    /* The fixup table follows the RAM image in flash (count, then offsets). */
    _neo_fixups_offset = LOADADDR(.data) + SIZEOF(.data);

    /DISCARD/ : {
        *(.comment .note* .eh_frame* .gnu.attributes)
    }
}

ASSERT(SIZEOF(.neo.header) == 0x94, "the applet header must be 0x94 bytes")
ASSERT(ADDR(.got) == ORIGIN(ram), "the GOT must start at A5")
ASSERT(LOADADDR(.data) == LOADADDR(.got) + SIZEOF(.got), "the RAM image must be contiguous in flash")
