.org 0x00
start:
    LDA fib_a
    STA 0xFD
loop:
    LDI #' '
    OUT
    LDA fib_b
    STA 0xFD

    MOV_AB
    LDA fib_a
    ADD B
    JC done

    STA fib_b
    MOV_BA
    STA fib_a
    JMP loop
done:
    LDI #'\n'
    OUT
    HLT

.org 0x40
fib_a:  .byte 0
fib_b:  .byte 1
