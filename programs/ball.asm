LDI 0
    STA 0xF0
    LDI 1
    STA 0xF1
    LDI 32
    STA 0xF3
frame_loop:
    LDI 10
    OUT
    LDI 91
    OUT
    LDI 0
    STA 0xF2
draw_loop:
    LDA 0xF2
    CMP 0xF0
    JZ draw_ball
    LDI 32
    OUT
    JMP next_col
draw_ball:
    LDI 79
    OUT
next_col:
    LDA 0xF2
    ADD one
    STA 0xF2
    CMP width
    JNZ draw_loop

    LDI 93
    OUT

    LDA 0xF1
    CMP one
    JNZ move_left

    LDA 0xF0
    ADD one
    STA 0xF0
    CMP max_pos
    JNZ after_move
    LDI 0
    STA 0xF1
    JMP after_move
move_left:
    LDA 0xF0
    SUB one
    STA 0xF0
    JNZ after_move
    LDI 1
    STA 0xF1
after_move:
    LDA 0xF3
    SUB one
    STA 0xF3
    JNZ frame_loop

    LDI 10
    OUT
    HLT

one:     .byte 1
width:   .byte 16
max_pos: .byte 15
