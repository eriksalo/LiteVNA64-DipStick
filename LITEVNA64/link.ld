/* DipStick for the LiteVNA 64: AT32F403ACGT7 behind Zeenko's bootloader.
 * After AetherVNA's link.ld. The bootloader owns 0x08000000-0x08003FFF and
 * starts the application at 0x08004000. RAM is limited to the 96 KB every
 * AT32F403A has. GPL v3 or later. */
MEMORY
{
  flash (rx)  : ORIGIN = 0x08004000, LENGTH = 1008K
  ram   (rwx) : ORIGIN = 0x20000000, LENGTH = 96K
}
ENTRY(reset_handler)
SECTIONS
{
  .text : {
    KEEP(*(.vectors))
    *(.text*)
    _existing_code_end = .;
    *(.guide_text*)                    /* the Antenna Guide's code (GD_FN in vna_modules/dt_guide.h) */
    _guide_code_end = .;
    *(.rodata*)
    _guide_tables = .;
    *(.guide_rodata*)                  /* its tables (GD_RO) */
    _guide_tables_end = .;
    . = ALIGN(4);
  } > flash
  ASSERT(_existing_code_end <= 0x08020000, "the code from before the Antenna Guide no longer ends below 0x08020000")
  .ARM.exidx : { *(.ARM.exidx* .gnu.linkonce.armexidx.*) . = ALIGN(4); } > flash
  _sidata = LOADADDR(.data);
  .data : { _sdata = .; *(.data*) . = ALIGN(4); _edata = .; } > ram AT > flash
  .bss (NOLOAD) : { _sbss = .; *(.bss*) *(COMMON) . = ALIGN(4); _ebss = .; } > ram
  .noinit (NOLOAD) : { *(.noinit*) . = ALIGN(4); _end_static = .; } > ram
  end = _end_static;
  _estack = ORIGIN(ram) + LENGTH(ram);
  ASSERT(_estack - _end_static >= 12K, "less than 12 KB of RAM left for the stack")
  /* Settings and calibrations live at 0x08050000 and up (board.h). */
  _image_end = LOADADDR(.data) + SIZEOF(.data);
  ASSERT(_image_end <= 0x08050000, "the image would overlap the saved settings")
}
