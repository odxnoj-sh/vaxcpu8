.org 0x00
start:
    LDI #13
    STA mul_a
    LDI #11
    STA mul_b
    CALL mul8

    LDA prod_lo
    STA 0xFD
    LDI #'\n'
    OUT
    HLT
mul8:
    LDI #0
    STA prod_lo
    STA prod_hi
    STA mc_hi
    LDA mul_a
    STA mc_lo

    LDA mul_b
    MOV_AB
    AND B
    JZ mul_done
mul_loop:
    MOV_BA
    AND one
    JZ shift_mc

    LDA prod_lo
    ADD mc_lo
    STA prod_lo
    LDA prod_hi
    JC add_low_carry
    ADD mc_hi
    STA prod_hi
    JMP shift_mc
add_low_carry:
    ADD mc_hi
    ADD one
    STA prod_hi
shift_mc:
    LDA mc_lo
    SHL
    STA mc_lo
    LDA mc_hi
    JC mc_carry_in
    SHL
    STA mc_hi
    JMP next_bit
mc_carry_in:
    SHL
    OR one
    STA mc_hi
next_bit:
    MOV_BA
    SHR
    MOV_AB
    JNZ mul_loop
mul_done:
    RET

.org 0xC0
mul_a:   .byte 13
mul_b:   .byte 11
prod_lo: .byte 0
prod_hi: .byte 0
mc_lo:   .byte 0
mc_hi:   .byte 0
one:     .byte 1
