.org 0x00
start:
    LDI #7
    STA passes
outer:
    LDI #0
    STA swapped

    LDI #arr0
    STA cmp_a+1
    STA load_a+1
    STA store_a+1
    LDI #arr1
    STA load_b+1
    STA store_b+1
    LDI #7
    STA count
inner:
load_b:
    LDA arr1
cmp_a:
    CMP arr0
    JC next_pair

    MOV_AB
load_a:
    LDA arr0
store_b:
    STA arr1
    MOV_BA
store_a:
    STA arr0
    LDI #1
    STA swapped
next_pair:
    LDA load_b+1
    ADD one
    STA load_b+1
    LDA cmp_a+1
    ADD one
    STA cmp_a+1
    LDA load_a+1
    ADD one
    STA load_a+1
    LDA store_b+1
    ADD one
    STA store_b+1
    LDA store_a+1
    ADD one
    STA store_a+1

    LDA count
    SUB one
    STA count
    JNZ inner

    LDA swapped
    AND one
    JZ output
    LDA passes
    SUB one
    STA passes
    JNZ outer
output:
    LDI #arr0
    STA out_load+1
    LDI #8
    STA out_count
out_loop:
out_load:
    LDA arr0
    STA 0xFD
    LDA out_count
    SUB one
    STA out_count
    JZ out_done
    LDI #' '
    OUT
    LDA out_load+1
    ADD one
    STA out_load+1
    JMP out_loop
out_done:
    LDI #'\n'
    OUT
    HLT

.org 0xC0
swapped: .byte 0
count:   .byte 0
passes:  .byte 0
out_count: .byte 0
one:     .byte 1
arr0:    .byte 42
arr1:    .byte 7
arr2:    .byte 255
arr3:    .byte 0
arr4:    .byte 128
arr5:    .byte 3
arr6:    .byte 99
arr7:    .byte 7
