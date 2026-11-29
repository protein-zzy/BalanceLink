.syntax unified
.cpu cortex-m3
.thumb

.section .isr_vector,"a",%progbits
.word _estack
.word Reset_Handler
.rept 14
.word Default_Handler
.endr
.rept 6
.word Default_Handler
.endr
.word EXTI0_IRQHandler
.word EXTI1_IRQHandler
.rept 15
.word Default_Handler
.endr
.word EXTI9_5_IRQHandler
.word Default_Handler
.word TIM1_UP_IRQHandler
.word Default_Handler
.word TIM1_CC_IRQHandler
.word Default_Handler
.word TIM3_IRQHandler
.word TIM4_IRQHandler
.rept 6
.word Default_Handler
.endr
.word USART1_IRQHandler
.word USART2_IRQHandler
.word Default_Handler
.word EXTI15_10_IRQHandler
.rept 2
.word Default_Handler
.endr

.section .text.Reset_Handler,"ax",%progbits
.global Reset_Handler
.thumb_func
Reset_Handler:
    ldr r0, =_sdata
    ldr r1, =_edata
    ldr r2, =_sidata
1:  cmp r0, r1
    bcs 2f
    ldr r3, [r2], #4
    str r3, [r0], #4
    b 1b
2:  ldr r0, =_sbss
    ldr r1, =_ebss
    movs r2, #0
3:  cmp r0, r1
    bcs 4f
    str r2, [r0], #4
    b 3b
4:  bl SystemInit
    bl main
    b Default_Handler

.thumb_func
Default_Handler:
    ldr r0, =0x40010C14 /* GPIOB BRR */
    movw r1, #0x8000  /* PB15 STBY */
    str r1, [r0]
    b .

.weak USART1_IRQHandler
.thumb_set USART1_IRQHandler, Default_Handler

.section .note.GNU-stack,"",%progbits
