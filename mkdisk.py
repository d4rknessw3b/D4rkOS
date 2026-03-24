"""
mkdisk.py - Создает образ жесткого диска FAT12 объемом 10 МБ для D4rkOS
Использование: python3 mkdisk.py <выходной.img> <boot.bin> <setup.bin> <kernel.bin>
"""
import sys, struct, os

IMG_SIZE    = 10 * 1024 * 1024      # 10 МБ
SECTOR      = 512
TOTAL_SECS  = IMG_SIZE // SECTOR     # 20480 секторов

# Структура диска:
#  Сектор 0:       MBR (boot.bin)
#  Секторы 1-32:   setup.bin (stage 2)
#  Секторы 33-159: kernel.bin (макс 63.5 КБ, 127 секторов)
#  Секторы 200+:   Раздел FAT12 (для файлов пользователя)

FAT12_BASE  = 200   # Раздел FAT12 начинается здесь
FAT12_SECS  = TOTAL_SECS - FAT12_BASE  # 20280 секторов под FAT12

# Геометрия FAT12 для раздела
BPS         = 512   # байт в секторе
SPC         = 4     # секторов в кластере (4 × 512 = 2048 Б)
RSVD        = 1     # зарезервированные секторы (сектор BPB)
NFATS       = 2
ROOT_ENTS   = 128   # записей в корневом каталоге
FAT_SZ      = 7     # размер FAT в секторах

# Пересчитываем с SPC=8 для надежности
SPC = 8
DATA_SECS   = FAT12_SECS - RSVD - NFATS * FAT_SZ - (ROOT_ENTS * 32 // BPS)
NUM_CLUSTERS = DATA_SECS // SPC
# Размер FAT: ceil(num_clusters * 1.5 / 512)
FAT_SZ = (NUM_CLUSTERS * 3 + 1023) // (2 * BPS)

ROOT_SECS   = ROOT_ENTS * 32 // BPS
DATA_START  = RSVD + NFATS * FAT_SZ + ROOT_SECS   # относительно FAT12_BASE

def make_bpb():
    """Создает сектор BPB (BIOS Parameter Block) для FAT12"""
    total = FAT12_SECS
    b = bytearray(512)
    # Прыжок на код загрузчика (здесь не нужен, это раздел данных)
    b[0:3] = b'\xEB\xFE\x90'
    b[3:11] = b'D4RKOS  '        # Имя OEM
    struct.pack_into('<H', b, 11, BPS)          # байт в секторе
    b[13] = SPC                                  # секторов в кластере
    struct.pack_into('<H', b, 14, RSVD)          # зарезервировано секторов
    b[16] = NFATS                                # количество таблиц FAT
    struct.pack_into('<H', b, 17, ROOT_ENTS)     # записей в корне
    struct.pack_into('<H', b, 19, total if total < 65536 else 0)  # всего секторов 16
    b[21] = 0xF8                                 # тип носителя (жесткий диск)
    struct.pack_into('<H', b, 22, FAT_SZ)        # размер FAT в секторах
    struct.pack_into('<H', b, 24, 63)            # секторов на дорожке
    struct.pack_into('<H', b, 26, 255)           # головок
    struct.pack_into('<I', b, 28, FAT12_BASE)    # скрытых секторов
    struct.pack_into('<I', b, 32, total if total >= 65536 else 0)  # всего секторов 32
    b[36] = 0x80                                 # номер диска (первый HDD)
    b[38] = 0x29                                 # сигнатура расширенной загрузки
    struct.pack_into('<I', b, 39, 0xD4120000)  # серийный номер тома
    b[43:54] = b'D4RKOS DATA'                   # имя тома (11 байт)
    b[54:62] = b'FAT12   '                       # тип ФС
    b[510:512] = b'\x55\xAA'
    return bytes(b)

def build_fat12(clusters_used):
    """Строит таблицу FAT12, помечая указанные кластеры как занятые"""
    entries = [0] * (FAT_SZ * BPS * 2 // 3 + 2)
    entries[0] = 0xFF8   # тип носителя
    entries[1] = 0xFFF   # зарезервировано
    # Помечаем занятые кластеры как конец цепочки (end-of-chain)
    for c in clusters_used:
        entries[c] = 0xFFF
    # Запаковываем FAT12 (1.5 байта на запись)
    fat = bytearray(FAT_SZ * BPS)
    for i in range(0, len(entries) - 1, 2):
        lo = entries[i] & 0xFFF
        hi = entries[i+1] & 0xFFF
        b0 = lo & 0xFF
        b1 = (lo >> 8) | ((hi & 0x0F) << 4)
        b2 = hi >> 4
        off = i * 3 // 2
        if off + 2 < len(fat):
            fat[off] = b0; fat[off+1] = b1; fat[off+2] = b2
    return bytes(fat)

def make_dir_entry(name8, ext3, cluster, size):
    """Создает 32-байтовую запись файла в директории FAT"""
    e = bytearray(32)
    nm = (name8 + '       ')[:8].encode()
    ex = (ext3 + '   ')[:3].encode()
    e[0:8] = nm; e[8:11] = ex
    e[11] = 0x20                           # атрибут: архив
    struct.pack_into('<H', e, 26, cluster) # начальный кластер
    struct.pack_into('<I', e, 28, size)    # размер файла
    return bytes(e)

def main():
    if len(sys.argv) < 5:
        print("Использование: python3 mkdisk.py out.img boot.bin setup.bin kernel.bin")
        sys.exit(1)

    out_img, boot_f, setup_f, kernel_f = sys.argv[1:5]

    boot   = open(boot_f,   'rb').read()
    setup  = open(setup_f,  'rb').read()
    kernel = open(kernel_f, 'rb').read()

    img = bytearray(IMG_SIZE)

    # --- Кладем MBR (boot.bin, всегда ровно 512 байт) ---
    img[0:512] = boot[:512]

    # --- Кладем setup.bin в секторы 1..32 ---
    setup_pad = setup + b'\x00' * (32 * SECTOR - len(setup))
    img[1 * SECTOR : 33 * SECTOR] = setup_pad[:32 * SECTOR]

    # --- Кладем kernel.bin в секторы 33..159 (всего 127 секторов) ---
    kernel_pad = kernel + b'\x00' * (127 * SECTOR - len(kernel))
    img[33 * SECTOR : 160 * SECTOR] = kernel_pad[:127 * SECTOR]

    # --- Строим раздел FAT12 начиная с сектора FAT12_BASE ---
    base = FAT12_BASE * SECTOR

    # BPB в секторе FAT12_BASE + 0
    bpb = make_bpb()
    img[base : base + SECTOR] = bpb

    # Создаем начальный файл README.TXT
    readme_text = (
        "Welcome to D4rkOS!\r\n"
        "This file is stored on the FAT12 filesystem.\r\n"
        "Cluster size: {} bytes\r\n"
        "Type 'ls' to list files, 'cat README.TXT' to read.\r\n"
    ).format(SPC * BPS).encode()
    
    d4rvim_text = b'\x00' * 5120

    readme_clusters = (len(readme_text) + SPC * BPS - 1) // (SPC * BPS)
    d4rvim_clusters = (len(d4rvim_text) + SPC * BPS - 1) // (SPC * BPS)
    
    used = []
    # кластер 2 и далее для README
    nxt = 2
    for i in range(readme_clusters): used.append(nxt + i)
    d4rvim_start = nxt + readme_clusters
    for i in range(d4rvim_clusters): used.append(d4rvim_start + i)

    # Копии FAT1 и FAT2 в секторах FAT12_BASE + RSVD
    fat_data = build_fat12(used)
    fat_off = base + RSVD * SECTOR
    img[fat_off : fat_off + FAT_SZ * SECTOR] = fat_data
    img[fat_off + FAT_SZ * SECTOR : fat_off + 2 * FAT_SZ * SECTOR] = fat_data

    # Корень диска в FAT12_BASE + RSVD + NFATS * FAT_SZ
    root_off = base + (RSVD + NFATS * FAT_SZ) * SECTOR
    de1 = make_dir_entry('README', 'TXT', 2, len(readme_text))
    de2 = make_dir_entry('D4RVIM', 'TXT', d4rvim_start, len(d4rvim_text))
    img[root_off : root_off + 32] = de1
    img[root_off + 32 : root_off + 64] = de2

    # Данные README.TXT начинаются с кластера 2 (DATA_START)
    data_off = base + DATA_START * SECTOR
    img[data_off : data_off + len(readme_text)] = readme_text
    
    # Данные D4RVIM.TXT
    d4_off = base + (DATA_START + (d4rvim_start - 2) * SPC) * SECTOR
    img[d4_off : d4_off + len(d4rvim_text)] = d4rvim_text

    with open(out_img, 'wb') as f:
        f.write(img)

    print(f"[mkdisk] {out_img} created ({IMG_SIZE // 1024 // 1024} MB)")
    print(f"[mkdisk] Kernel: {len(kernel)} bytes at sectors 33-159")
    print(f"[mkdisk] FAT12 partition: sector {FAT12_BASE}+ ({FAT12_SECS} sectors)")
    print(f"[mkdisk] Data start (relative): sector {DATA_START}")
    
    d4_lba = FAT12_BASE + DATA_START + (d4rvim_start - 2) * SPC
    print(f"Update EDIT_SECTOR in kernel.c to: {d4_lba}")

if __name__ == '__main__':
    main()
