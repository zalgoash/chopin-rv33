.section .init, "ax"
.global _start
.type _start, @function

_start:
    j bootEntry

    .align 2
trapHandler:
    li t0, 0x140
    csrr t1, mcause
    sw t1, 0(t0)
    csrr t1, mepc
    sw t1, 4(t0)
    csrr t1, mtval
    sw t1, 8(t0)
trapLoop:
    j trapLoop

bootEntry:
.option push
.option norelax
    la gp, __global_pointer$
.option pop

    la t0, trapHandler
    csrw mtvec, t0

    li t0, 0x6000
    csrs mstatus, t0
    csrw fcsr, zero

    csrr a0, mhartid
    bnez a0, core1Stack
    li sp, 0x0017e000

    la t1, bssStart
    la t2, bssEnd
bssLoop:
    bgeu t1, t2, enterMain
    sw zero, 0(t1)
    addi t1, t1, 4
    j bssLoop

core1Stack:
    li sp, 0x0017c000

enterMain:
    tail rv33Main
