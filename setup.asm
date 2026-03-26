; ============================================================
; D4rkOS Stage 2 - 16-битный Setup
; Загружается по адресу 0x0900:0x0000 первым этапом (Stage 1)
; Задачи: Включить A20, поставить видеорежим, загрузить ядро, прыгнуть в 32-битный PM
; ============================================================
BITS 16
ORG 0x0000

setup_start:
    mov ax, 0x0900
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0xFFFE
    mov [boot_drv], dl

    ; ------ Печатаем сообщение (мы всё еще в реальном режиме) ------
    mov si, msg_loading
    call print16

    ; ------ Ставим VGA режим 03h (текст 80x25) ------
    mov ax, 0x0003
    int 0x10

    ; ------ Включаем линию A20 через быстрый порт 0x92 ------
    in al, 0x92
    or al, 0x02
    and al, 0xFE
    out 0x92, al

    ; ------ Загружаем ядро в два этапа ------
    ; Этап 1: Загружаем первые 127 секторов (63.5 КБ) по адресу 0x10000
    mov dl, [boot_drv]
    mov ah, 0x42
    mov si, kern_dap
    int 0x13
    jc .load_err

    ; Этап 2: Загружаем оставшиеся секторы (128-255) по адресу 0x10000 + 127*512
    mov dl, [boot_drv]
    mov ah, 0x42
    mov si, kern_dap2
    int 0x13
    jc .load_err

    ; ------ Считаем физический адрес GDT (DS=0x0900, база=0x9000) ------
    ; gdt_phys = DS*16 + смещение_gdt
    xor eax, eax
    mov ax, ds
    shl eax, 4
    add eax, gdt
    mov [gdt_desc + 2], eax

    ; ------ Загружаем GDT и переходим в Защищенный режим (Protected Mode) ------
    lgdt [gdt_desc]
    cli
    mov eax, cr0
    or eax, 1
    mov cr0, eax

    ; Дальний прыжок в 32-битное ядро (селектор кода 0x08, адрес 0x10000)
    jmp dword 0x08:0x10000

.load_err:
    mov ax, 0x0003      ; возвращаемся в текстовый режим, если что
    int 0x10
    mov si, msg_err
    call print16
    cli
    hlt

; ------ Помощник для печати в 16 битах ------
print16:
    pusha
.lp:
    lodsb
    or al, al
    jz .done
    mov ah, 0x0E
    xor bh, bh
    int 0x10
    jmp .lp
.done:
    popa
    ret

boot_drv: db 0

; DAP для загрузки первой части ядра (секторы 33-159)
align 4
kern_dap:
    db 0x10, 0          ; размер, зарезервировано
    dw 127              ; количество секторов (безопасный лимит для совместимости)
    dw 0x0000           ; смещение буфера
    dw 0x1000           ; сегмент буфера (0x10000 физически)
    dq 33               ; начальный сектор LBA

; DAP для загрузки второй части ядра (секторы 160-287)
align 4
kern_dap2:
    db 0x10, 0          ; размер, зарезервировано
    dw 128              ; количество секторов (оставшаяся часть)
    dw 0xFE00           ; смещение буфера (127*512 = 0xFE00)
    dw 0x1000           ; сегмент буфера
    dq 160              ; начальный сектор LBA (33 + 127)

msg_loading: db 'D4rkOS: Entering Protected Mode...', 0x0D, 0x0A, 0
msg_err:     db 'KERNEL LOAD ERROR!', 0x0D, 0x0A, 0

; ------ GDT (Глобальная таблица дескрипторов) ------
align 8
gdt:
    dq 0x0000000000000000   ; [0x00] Нулевой дескриптор
    dq 0x00CF9A000000FFFF   ; [0x08] Код: база=0, лимит=4ГБ, ring0, 32-bit
    dq 0x00CF92000000FFFF   ; [0x10] Данные: база=0, лимит=4ГБ, ring0, 32-bit
gdt_end:

gdt_desc:
    dw gdt_end - gdt - 1    ; лимит (размер таблицы)
    dd 0x00000000           ; база (заполняется в коде выше)
