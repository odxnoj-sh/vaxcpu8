.org 0x00
start:
    LDI #msg
    STA load_ch+1
loop:
load_ch:
    LDA msg
    CMP zero
    JZ done
    OUT
    LDA load_ch+1
    ADD one
    STA load_ch+1
    JMP loop
done:
    HLT

one:  .byte 1
zero: .byte 0

.org 0x40
msg:  .byte "Hello, VaxCPU-8!\n", 0
