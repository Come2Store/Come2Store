ENTRY(_start)
SECTIONS {
 . = 0;
 __image_start = .;
 .text : { *(.text.launcher) *(.text*) }
 . = ALIGN(0x4000);
 .rodata : { *(.rodata*) }
 .dynsym : { *(.dynsym) }
 .gnu.hash : { *(.gnu.hash) }
 .hash : { *(.hash) }
 .dynstr : { *(.dynstr) }
 . = ALIGN(0x4000);
 .data : { *(.data*) }
 .dynamic : { *(.dynamic) }
 .bss : { *(.bss*) *(COMMON) }
 .tail : { QUAD(0x3d444e452d4c3243) } /* "C2L-END=": the guard checks whether the file is complete */
 __image_end = .;
 /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
