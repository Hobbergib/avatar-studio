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
    embed scenes_pack, "assets/scenes.pack"
    embed cutout_net, "assets/cutout.bin"
    embed web_roots, "assets/roots.bin"
    .section .note.GNU-stack,"",@progbits
