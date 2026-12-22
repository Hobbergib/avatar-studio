/* Files built into the program. */
    .section .rodata
    .macro embed name, file
    .global \name, \name\()_end
    .balign 16
\name:
    .incbin "\file"
\name\()_end:
    .byte 0
    .endm
    embed font_title, "assets/title.ttf"
    embed font_text, "assets/text.ttf"
    embed font_bold, "assets/text-bold.ttf"
    .section .note.GNU-stack,"",@progbits
