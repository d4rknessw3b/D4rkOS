; ============================================================
; D4rkOS Kernel Entry (32-битная точка входа)
; Линкуется по адресу 0x10000 скриптом linker.ld
; Настраивает сегменты и стек, затем вызывает kernel_main()
; ============================================================
BITS 32

global _start
extern kernel_main

_start:
    ; Ставим все сегментные регистры данных на наш плоский 32-битный дескриптор (GDT[2] = 0x10)
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    ; Настраиваем стек пониже ядра (по адресу 0x9F000)
    mov esp, 0x9F000

    ; Вызываем ядро на Си
    call kernel_main

    ; Сюда мы никогда не должны вернуться
.hang:
    cli
    hlt
    jmp .hang

global isr_irq0
global isr_irq1
extern irq0_handler
extern irq1_handler

isr_irq0:
    pusha
    cld
    call irq0_handler
    popa
    iret

isr_irq1:
    pusha
    cld
    call irq1_handler
    popa
    iret

global isr_panic
extern panic_handler

isr_panic:
    cli
    pusha
    cld
    call panic_handler
    hlt
