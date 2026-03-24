; ============================================================
; D4rkOS Stage 1 - Загрузчик MBR
; Загружает Stage 2 (setup.asm) из секторов 1-32 по адресу 0x0900:0x0000
; ============================================================
BITS 16
ORG 0x7C00

start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00
    sti
    mov [drive], dl

    ; Используем расширенное прерывание BIOS LBA read (int 0x13 AH=0x42)
    mov ax, 0x0900
    mov es, ax
    xor bx, bx

    mov si, dap
    mov ah, 0x42
    mov dl, [drive]
    int 0x13
    jc .err

    mov dl, [drive]
    jmp 0x0900:0x0000

.err:
    mov si, err_msg
.p: lodsb
    or al, al
    jz .halt
    mov ah, 0x0E
    xor bh, bh
    int 0x10
    jmp .p
.halt:
    cli
    hlt

drive:   db 0

; Дисковый адресный пакет (DAP) для чтения через LBA
align 4
dap:
    db 0x10     ; размер пакета
    db 0        ; зарезервировано
    dw 32       ; сколько секторов читать (32 × 512 = 16 КБ для setup)
    dw 0x0000   ; смещение буфера
    dw 0x0900   ; сегмент буфера (0x0900:0x0000 = 0x9000 физически)
    dq 1        ; начальный сектор LBA

err_msg: db 'Boot Error', 0

times 510-($-$$) db 0
dw 0xAA55
