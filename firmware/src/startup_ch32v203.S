/* Vector table and start-up for the CH32V203. */
    .section .init, "ax", @progbits
    .globl _start
    .align 1
_start:
    j   handle_reset

    .section .vector, "ax", @progbits
    .align 6
    .globl vectors
vectors:
    .word _start
    .rept 11
    .word unexpected
    .endr
    .word SysTick_Handler                /* 12 */
    .rept 14
    .word unexpected
    .endr
    .word DMA1_Channel1_IRQHandler       /* 27 */
    .rept 35
    .word unexpected
    .endr

    .section .text.startup, "ax", @progbits
    .align 1
/* Anything unexpected ends here, and the watchdog restarts the radio. */
unexpected:
    j   unexpected

    .align 1
handle_reset:
    .option push
    .option norelax
    la  gp, __global_pointer$
    .option pop
    la  sp, _estack
    la  a0, _sidata
    la  a1, _sdata
    la  a2, _edata
1:  bgeu a1, a2, 2f
    lw  t0, 0(a0)
    sw  t0, 0(a1)
    addi a0, a0, 4
    addi a1, a1, 4
    j   1b
2:  la  a1, _sbss
    la  a2, _ebss
3:  bgeu a1, a2, 4f
    sw  zero, 0(a1)
    addi a1, a1, 4
    j   3b
4:  li  t0, 0x1f
    csrw 0xbc0, t0                       /* WCH: pipeline and branch prediction on */
    csrw 0x804, zero                     /* WCH: no hardware stacking, no nested interrupts */
    la  t0, vectors
    ori t0, t0, 3                        /* WCH: table of addresses, one per interrupt */
    csrw mtvec, t0
    li  t0, 0x1888                       /* machine mode, interrupts on after mret */
    csrw mstatus, t0
    la  t0, main
    csrw mepc, t0
    mret
