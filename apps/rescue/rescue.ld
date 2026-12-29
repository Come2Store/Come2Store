ENTRY(_start)
SECTIONS {
  . = 0;
  __image_start = .;
  .text : { *(.text.start) *(.text*) }
  .rodata : { *(.rodata*) }
  .data : { *(.data*) *(.got*) *(.bss*) *(COMMON) BYTE(0) }
  __image_end = .;
  /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) *(.dyn*) *(.gnu*) *(.hash) }
}
