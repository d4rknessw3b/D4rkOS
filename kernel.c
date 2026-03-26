/* D4rkOS v1.0 - Ядро 32-битной системы
 * VGA текст 80x25 | Клавиатура | ATA PIO | FAT12 | Полноценный Shell
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* =========================================================  ВВОД/ВЫВОД ЧЕРЕЗ
 * ПОРТЫ
 * ========================================================= */
static inline uint8_t inb(uint16_t p) {
  uint8_t v;
  __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p));
  return v;
}
static inline uint16_t inw(uint16_t p) {
  uint16_t v;
  __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p));
  return v;
}
static inline void outb(uint16_t p, uint8_t v) {
  __asm__ volatile("outb %0,%1" ::"a"(v), "Nd"(p));
}
static inline void outw(uint16_t p, uint16_t v) {
  __asm__ volatile("outw %0,%1" ::"a"(v), "Nd"(p));
}

/* =========================================================  VGA ТЕКСТОВЫЙ
 * РЕЖИМ 80x25
 * ========================================================= */
#define VGA_TEXT ((volatile uint16_t *)0xB8000)
#define VGA_COLS 80
#define VGA_ROWS 25

/* VGA цвета */
#define VGA_COLOR_BLACK 0x00
#define VGA_COLOR_BLUE 0x01
#define VGA_COLOR_GREEN 0x02
#define VGA_COLOR_CYAN 0x03
#define VGA_COLOR_RED 0x04
#define VGA_COLOR_MAGENTA 0x05
#define VGA_COLOR_BROWN 0x06
#define VGA_COLOR_LIGHT_GREY 0x07
#define VGA_COLOR_DARK_GREY 0x08
#define VGA_COLOR_LIGHT_BLUE 0x09
#define VGA_COLOR_LIGHT_GREEN 0x0A
#define VGA_COLOR_LIGHT_CYAN 0x0B
#define VGA_COLOR_LIGHT_RED 0x0C
#define VGA_COLOR_LIGHT_MAGENTA 0x0D
#define VGA_COLOR_YELLOW 0x0E
#define VGA_COLOR_WHITE 0x0F

static int tx = 0, ty = 0;
static uint8_t color = VGA_COLOR_LIGHT_GREEN;

static void vga_setc(uint8_t c) { color = c; }

static void vga_update_cursor(void) {
  uint16_t pos = (uint16_t)(ty * VGA_COLS + tx);
  outb(0x3D4, 14);
  outb(0x3D5, pos >> 8);
  outb(0x3D4, 15);
  outb(0x3D5, pos & 0xFF);
}

static void vga_clear(uint8_t c) {
  color = c;
  for (int i = 0; i < VGA_COLS * VGA_ROWS; i++)
    VGA_TEXT[i] = (uint16_t)c << 8 | ' ';
  tx = 0;
  ty = 0;
  vga_update_cursor();
}

static void vga_putc(char c) {
  if (c == '\n') {
    tx = 0;
    ty++;
    goto scr;
  }
  if (c == '\r') {
    tx = 0;
    return;
  }
  if (c == '\b') {
    if (tx > 0) {
      tx--;
      VGA_TEXT[ty * VGA_COLS + tx] = (uint16_t)color << 8 | ' ';
    }
    return;
  }
  if (tx >= VGA_COLS) {
    tx = 0;
    ty++;
  }
scr:
  if (ty >= VGA_ROWS) {
    for (int r = 0; r < VGA_ROWS - 1; r++)
      for (int cc = 0; cc < VGA_COLS; cc++)
        VGA_TEXT[r * VGA_COLS + cc] = VGA_TEXT[(r + 1) * VGA_COLS + cc];
    for (int cc = 0; cc < VGA_COLS; cc++)
      VGA_TEXT[(VGA_ROWS - 1) * VGA_COLS + cc] = (uint16_t)color << 8 | ' ';
    ty = VGA_ROWS - 1;
  }
  if (c == '\n')
    return;
  VGA_TEXT[ty * VGA_COLS + tx] = (uint16_t)color << 8 | (uint8_t)c;
  tx++;
}

static void vga_puts(const char *s) {
  while (*s)
    vga_putc(*s++);
  vga_update_cursor();
}

static void draw_header(void) {
  uint8_t old = color;
  for (int i = 0; i < VGA_COLS; i++)
    VGA_TEXT[i] = (uint16_t)0x1E << 8 | ' ';
  const char *t = " D4rkOS v1.0 | 32-bit PM | ATA+FAT12 | Type 'help' ";
  int s = 0;
  for (int i = 0; t[i]; i++)
    s++;
  s = (VGA_COLS - s) / 2;
  if (s < 0)
    s = 0;
  for (int i = 0; t[i]; i++)
    VGA_TEXT[s + i] = (uint16_t)0x1E << 8 | t[i];
  color = old;
}

/* Функции для печати чисел */
static void vga_putdec(uint32_t n) {
  if (!n) {
    vga_putc('0');
    return;
  }
  char b[11];
  int i = 10;
  b[10] = 0;
  while (n) {
    b[--i] = '0' + n % 10;
    n /= 10;
  }
  vga_puts(&b[i]);
}
static void vga_puthex(uint32_t n) {
  const char *h = "0123456789ABCDEF";
  char b[9];
  b[8] = 0;
  for (int i = 7; i >= 0; i--) {
    b[i] = h[n & 0xF];
    n >>= 4;
  }
  vga_puts(b);
}

/* =========================================================  IDT / IRQ /
 * ТАЙМЕРЫ
 * ========================================================= */
/* PIC (Programmable Interrupt Controller) порты */
#define PIC1_CMD 0x20
#define PIC1_DATA 0x21
#define PIC2_CMD 0xA0
#define PIC2_DATA 0xA1
#define PIC_EOI 0x20

struct idt_entry {
  uint16_t isr_low;
  uint16_t sel;
  uint8_t res;
  uint8_t attr;
  uint16_t isr_high;
} __attribute__((packed));
struct idtr {
  uint16_t limit;
  uint32_t base;
} __attribute__((packed));

static struct idt_entry idt[256];
static struct idtr idtr;

static void idt_set(uint8_t vector, void *isr, uint8_t flags) {
  struct idt_entry *d = &idt[vector];
  d->isr_low = (uint32_t)(uintptr_t)isr & 0xFFFF;
  d->sel = 0x08;
  d->res = 0;
  d->attr = flags;
  d->isr_high = ((uint32_t)(uintptr_t)isr >> 16) & 0xFFFF;
}

extern void isr_irq0(void);
extern void isr_irq1(void);
extern void isr_panic(void);

void panic_handler(void) {
  uint8_t c = 0x4F; // Белый текст на красном фоне
  for (int i = 0; i < VGA_COLS * VGA_ROWS; i++)
    VGA_TEXT[i] = (uint16_t)c << 8 | ' ';
  tx = 0;
  ty = 0;
  color = c;
  vga_puts("\n\n  [!!!] KERNEL PANIC: CPU EXCEPTION [!!!]\n\n");
  vga_puts("  An unhandled CPU exception (Page Fault, Div/0, etc.)\n");
  vga_puts("  was intercepted before Triple Fault / Reboot.\n\n");
  vga_puts("  System Halted.\n");
  for (;;)
    __asm__ volatile("cli\nhlt");
}

static volatile uint32_t timer_ticks = 0;
#define KB_BUF_SIZE 64
static volatile uint8_t kb_buffer[KB_BUF_SIZE];
static volatile uint8_t kb_head = 0, kb_tail = 0;
static volatile bool shift_pressed = false;

void irq0_handler(void) {
  timer_ticks++;
  outb(PIC1_CMD, PIC_EOI);
}

void irq1_handler(void) {
  uint8_t sc = inb(0x60);
  if (sc == 0x2A || sc == 0x36)
    shift_pressed = true;
  else if (sc == 0xAA || sc == 0xB6)
    shift_pressed = false;
  else {
    uint8_t nh = (kb_head + 1) % KB_BUF_SIZE;
    if (nh != kb_tail) {
      kb_buffer[kb_head] = sc;
      kb_head = nh;
    }
  }
  outb(PIC1_CMD, PIC_EOI);
}

static void idt_init(void) {
  idtr.base = (uint32_t)(uintptr_t)&idt[0];
  idtr.limit = sizeof(idt) - 1;
  /* Заполняем все 256 векторов обработчиком паники, чтобы ловить любые ошибки
   */
  for (int i = 0; i < 256; i++)
    idt_set(i, isr_panic, 0x8E);

  outb(PIC1_CMD, 0x11);
  outb(PIC2_CMD, 0x11);
  outb(PIC1_DATA, 0x20);
  outb(PIC2_DATA, 0x28);
  outb(PIC1_DATA, 0x04);
  outb(PIC2_DATA, 0x02);
  outb(PIC1_DATA, 0x01);
  outb(PIC2_DATA, 0x01);
  outb(PIC1_DATA, 0xFC);
  outb(PIC2_DATA, 0xFF);

  idt_set(0x20, isr_irq0, 0x8E);
  idt_set(0x21, isr_irq1, 0x8E);
  __asm__ volatile("lidt %0" : : "m"(idtr));
  __asm__ volatile("sti");
}

/* =========================================================  ЗАДЕРЖКИ / ПИЩАЛКА
 * ========================================================= */
static void delay_ms(uint32_t ms) {
  uint32_t start = timer_ticks;
  while (timer_ticks - start < ms)
    __asm__ volatile("hlt");
}
static void delay_us(uint32_t us) { 
  /* Примечание: минимальная задержка ~1мс из-за разрешения таймера */
  if (us < 1000) us = 1000;
  delay_ms((us + 999) / 1000); 
}

static void beep(uint32_t freq, uint32_t ms) {
  uint32_t div = 1193180 / freq;
  outb(0x43, 0xB6);
  outb(0x42, (uint8_t)div);
  outb(0x42, (uint8_t)(div >> 8));
  uint8_t old = inb(0x61);
  outb(0x61, old | 3);
  delay_ms(ms);
  outb(0x61, old & 0xFC);
}

/* =========================================================  ГЕНЕРАТОР СЛУЧАЙНЫХ ЧИСЕЛ (PRNG)
 * ========================================================= */
static uint32_t rand_seed = 1;

static void srand(uint32_t seed) {
  rand_seed = seed;
}

static uint32_t rand(void) {
  /* Linear Congruential Generator (LCG) */
  rand_seed = (rand_seed * 1103515245 + 12345) & 0x7FFFFFFF;
  return rand_seed;
}

static uint32_t rand_range(uint32_t min, uint32_t max) {
  if (min >= max) return min;
  return min + (rand() % (max - min + 1));
}

/* =========================================================  МЕДЛЕННАЯ ПЕЧАТЬ И
 * АНИМАЦИИ
 * ========================================================= */
static void slow_puts(const char *s, uint32_t ms_per_char) {
  while (*s) {
    vga_putc(*s++);
    delay_ms(ms_per_char);
  }
}
static void progress_bar(int n, uint32_t ms_per_step) {
  vga_putc('[');
  for (int i = 0; i < n; i++) {
    delay_ms(ms_per_step);
    vga_putc('#');
  }
  vga_puts("]\n");
}

/* =========================================================  CMOS / ДАТА И
 * ВРЕМЯ
 * ========================================================= */
static uint8_t cmos_read(uint8_t reg) {
  outb(0x70, reg);
  return inb(0x71);
}
/* Конвертируем BCD в обычное число */
static uint8_t bcd2bin(uint8_t v) { return (v >> 4) * 10 + (v & 0xF); }

static void print_datetime(void) {
  uint8_t s = bcd2bin(cmos_read(0));
  uint8_t m = bcd2bin(cmos_read(2));
  uint8_t h = bcd2bin(cmos_read(4));
  uint8_t dy = bcd2bin(cmos_read(7));
  uint8_t mo = bcd2bin(cmos_read(8));
  uint8_t yr = bcd2bin(cmos_read(9));
  vga_puts("  Date: 20");
  vga_putdec(yr);
  vga_putc('-');
  if (mo < 10)
    vga_putc('0');
  vga_putdec(mo);
  vga_putc('-');
  if (dy < 10)
    vga_putc('0');
  vga_putdec(dy);
  vga_puts("  Time: ");
  if (h < 10)
    vga_putc('0');
  vga_putdec(h);
  vga_putc(':');
  if (m < 10)
    vga_putc('0');
  vga_putdec(m);
  vga_putc(':');
  if (s < 10)
    vga_putc('0');
  vga_putdec(s);
  vga_putc('\n');
}

/* =========================================================  КЛАВИАТУРА
 * ========================================================= */
static const char sc_map[] = {
    0,    0,   '1',  '2',  '3', '4', '5',  '6', '7', '8', '9',
    '0',  '-', '=',  '\b', /* [1]=0: ESC пока не мапим в шелле */
    '\t', 'q', 'w',  'e',  'r', 't', 'y',  'u', 'i', 'o', 'p',
    '[',  ']', '\n', 0,    'a', 's', 'd',  'f', 'g', 'h', 'j',
    'k',  'l', ';',  '\'', '`', 0,   '\\', 'z', 'x', 'c', 'v',
    'b',  'n', 'm',  ',',  '.', '/', 0,    '*', 0,   ' '};
static const char sc_map_shift[] = {
    0,   0,   '!',  '@',  '#',  '$', '%', '^', '&', '*', '(', ')',
    '_', '+', '\b', '\t', 'Q',  'W', 'E', 'R', 'T', 'Y', 'U', 'I',
    'O', 'P', '{',  '}',  '\n', 0,   'A', 'S', 'D', 'F', 'G', 'H',
    'J', 'K', 'L',  ':',  '"',  '~', 0,   '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M',  '<',  '>',  '?', 0,   '*', 0,   ' '};

static char kb_getchar(void) {
  for (;;) {
    while (kb_head == kb_tail)
      __asm__ volatile("hlt");
    uint8_t sc = kb_buffer[kb_tail];
    kb_tail = (kb_tail + 1) % KB_BUF_SIZE;

    if (sc == 0xE0) {
      while (kb_head == kb_tail)
        __asm__ volatile("hlt");
      kb_tail = (kb_tail + 1) % KB_BUF_SIZE; /* выкидываем расширенный байт */
      continue;
    }
    if (sc & 0x80)
      continue;
    if (sc < sizeof(sc_map)) {
      char c = shift_pressed ? sc_map_shift[sc] : sc_map[sc];
      if (c)
        return c;
    }
  }
}

/* =========================================================  ATA PIO (РАБОТА С
 * ДИСКОМ)
 * ========================================================= */
#define ATA_DATA 0x1F0
#define ATA_COUNT 0x1F2
#define ATA_LBA0 0x1F3
#define ATA_LBA1 0x1F4
#define ATA_LBA2 0x1F5
#define ATA_DRIVE 0x1F6
#define ATA_STATUS 0x1F7
#define ATA_CMD 0x1F7

static bool ata_ready(void) {
  uint8_t st;
  for (int i = 0; i < 100000; i++) {
    st = inb(ATA_STATUS);
    if (!(st & 0x80) && (st & 0x08))
      return true;
    if (!(st & 0x80) && !(st & 0x40))
      continue;
  }
  return false;
}

static void ata_setup(uint32_t lba) {
  while (inb(ATA_STATUS) & 0x80)
    ;
  outb(ATA_DRIVE, 0xE0 | ((lba >> 24) & 0x0F));
  outb(ATA_COUNT, 1);
  outb(ATA_LBA0, lba & 0xFF);
  outb(ATA_LBA1, (lba >> 8) & 0xFF);
  outb(ATA_LBA2, (lba >> 16) & 0xFF);
}

static bool ata_read(uint32_t lba, uint8_t *buf) {
  ata_setup(lba);
  outb(ATA_CMD, 0x20);
  if (!ata_ready())
    return false;
  uint16_t *d = (uint16_t *)buf;
  for (int i = 0; i < 256; i++)
    d[i] = inw(ATA_DATA);
  return true;
}

static bool ata_write(uint32_t lba, const uint8_t *buf) {
  ata_setup(lba);
  outb(ATA_CMD, 0x30);
  while (!(inb(ATA_STATUS) & 0x08))
    ;
  const uint16_t *s = (const uint16_t *)buf;
  for (int i = 0; i < 256; i++)
    outw(ATA_DATA, s[i]);
  while (inb(ATA_STATUS) & 0x80)
    ;
  return true;
}

/* =========================================================  ФАЙЛОВАЯ СИСТЕМА
 * FAT12
 * ========================================================= */
#define FAT12_BASE 300

static uint8_t fat_spc;
static uint16_t fat_rsvd, fat_fatsz, fat_rootents;
static uint8_t fat_nfats;
static uint32_t fat_root_lba, fat_data_lba;

typedef struct __attribute__((packed)) {
  char name[8], ext[3];
  uint8_t attr, res[10];
  uint16_t time, date, cluster;
  uint32_t size;
} DirEntry;

typedef struct __attribute__((packed)) {
  uint8_t order;
  uint16_t name1[5];
  uint8_t attr;
  uint8_t type;
  uint8_t checksum;
  uint16_t name2[6];
  uint16_t zero;
  uint16_t name3[2];
} LFNDirEntry;

static bool fat12_init(void) {
  uint8_t bpb[512];
  if (!ata_read(FAT12_BASE, bpb))
    return false;
  fat_spc = bpb[13];
  fat_rsvd = *(uint16_t *)(bpb + 14);
  fat_nfats = bpb[16];
  fat_rootents = *(uint16_t *)(bpb + 17);
  fat_fatsz = *(uint16_t *)(bpb + 22);
  fat_root_lba = fat_rsvd + fat_nfats * fat_fatsz;
  fat_data_lba = fat_root_lba + (fat_rootents * 32 + 511) / 512;
  return true;
}

static uint8_t raw_fat[8192];
static uint16_t current_dir_cl = 0;
static char current_path[256] = "/";
static uint8_t cur_dir_buf[8192];
static uint32_t cur_dir_ents = 0;

static bool fat_read_sec(uint32_t lba, uint8_t *buf, uint32_t c) {
  for (uint32_t s = 0; s < c; s++)
    if (!ata_read(lba + s, buf + s * 512))
      return false;
  return true;
}
static bool fat_write_sec(uint32_t lba, const uint8_t *buf, uint32_t c) {
  for (uint32_t s = 0; s < c; s++)
    if (!ata_write(lba + s, buf + s * 512))
      return false;
  return true;
}

static uint16_t fat_get(uint16_t cl);
static int vslen(const char *s);
static void vscpy(char *d, const char *s, int max);
static void format_fname(const char *in, char *n8, char *e3);

static bool seq(const char *a, const char *b) {
  while (*a && *b && *a == *b) {
    a++;
    b++;
  }
  return !*a && !*b;
}
static bool starts(const char *s, const char *p) {
  while (*p) {
    if (*s++ != *p++)
      return false;
  }
  return true;
}

static uint8_t lfn_checksum(const uint8_t *name) {
  uint8_t sum = 0;
  for (int i = 0; i < 11; i++)
    sum = (((sum & 1) << 7) | (sum >> 1)) + name[i];
  return sum;
}

static bool resolve_file(const char *target, DirEntry **out_de,
                         uint32_t *entry_idx) {
  char lfn_buf[256];
  for (int i = 0; i < 256; i++)
    lfn_buf[i] = 0;
  uint8_t checksum = 0;
  bool gathering = false;

  DirEntry *de = (DirEntry *)cur_dir_buf;
  for (uint32_t i = 0; i < cur_dir_ents; i++, de++) {
    if (!de->name[0])
      break;
    if ((uint8_t)de->name[0] == 0xE5) {
      gathering = false;
      continue;
    }

    if (de->attr == 0x0F) {
      LFNDirEntry *ld = (LFNDirEntry *)de;
      if (ld->order & 0x40) {
        gathering = true;
        for (int k = 0; k < 256; k++)
          lfn_buf[k] = 0;
        checksum = ld->checksum;
      } else if (!gathering || checksum != ld->checksum) {
        gathering = false;
        continue;
      }
      int seqn = (ld->order & 0x3F) - 1;
      if (seqn >= 0 && seqn < 20) {
        int off = seqn * 13;
        for (int k = 0; k < 5; k++)
          lfn_buf[off + k] = (char)(ld->name1[k] & 0xFF);
        for (int k = 0; k < 6; k++)
          lfn_buf[off + 5 + k] = (char)(ld->name2[k] & 0xFF);
        for (int k = 0; k < 2; k++)
          lfn_buf[off + 11 + k] = (char)(ld->name3[k] & 0xFF);
      }
      continue;
    }

    if (de->attr & 0x08) {
      gathering = false;
      continue;
    } // Метка тома (Volume ID)

    bool match = false;
    if (gathering && checksum == lfn_checksum((const uint8_t *)de->name)) {
      for (int m = 0; m < 256; m++)
        if (lfn_buf[m] == (char)0xFF)
          lfn_buf[m] = 0;
      if (seq(target, lfn_buf))
        match = true;
    }
    gathering = false;

    if (!match) {
      char n8[8], e3[3];
      format_fname(target, n8, e3);
      bool sm = true;
      for (int j = 0; j < 8; j++)
        if (de->name[j] != n8[j])
          sm = false;
      for (int j = 0; j < 3; j++)
        if (de->ext[j] != e3[j])
          sm = false;
      match = sm;
    }

    if (match) {
      if (out_de)
        *out_de = de;
      if (entry_idx)
        *entry_idx = i;
      return true;
    }
  }
  return false;
}

static bool load_dir(uint16_t dir_cl) {
  if (dir_cl == 0) {
    uint32_t rsz = (fat_rootents * 32 + 511) / 512;
    cur_dir_ents = fat_rootents;
    return fat_read_sec(FAT12_BASE + fat_root_lba, cur_dir_buf, rsz);
  } else {
    uint16_t cl = dir_cl;
    uint32_t br = 0;
    while (cl >= 2 && cl < 0xFF8) {
      uint32_t clba = FAT12_BASE + fat_data_lba + (cl - 2) * fat_spc;
      if (br >= sizeof(cur_dir_buf))
        break;
      if (!fat_read_sec(clba, cur_dir_buf + br, fat_spc))
        return false;
      br += fat_spc * 512;
      cl = fat_get(cl);
    }
    cur_dir_ents = br / 32;
    return true;
  }
}
static bool save_dir(uint16_t dir_cl) {
  if (dir_cl == 0) {
    uint32_t rsz = (fat_rootents * 32 + 511) / 512;
    return fat_write_sec(FAT12_BASE + fat_root_lba, cur_dir_buf, rsz);
  } else {
    uint16_t cl = dir_cl;
    uint32_t bw = 0;
    while (cl >= 2 && cl < 0xFF8) {
      uint32_t clba = FAT12_BASE + fat_data_lba + (cl - 2) * fat_spc;
      if (bw >= cur_dir_ents * 32)
        break;
      if (!fat_write_sec(clba, cur_dir_buf + bw, fat_spc))
        return false;
      bw += fat_spc * 512;
      cl = fat_get(cl);
    }
    return true;
  }
}

static uint16_t fat_get(uint16_t cl) {
  uint32_t off = cl + cl / 2;
  uint16_t v = *(uint16_t *)(raw_fat + off);
  return (cl & 1) ? (v >> 4) : (v & 0x0FFF);
}
static void fat_set(uint16_t cl, uint16_t val) {
  uint32_t off = cl + cl / 2;
  uint16_t v = *(uint16_t *)(raw_fat + off);
  if (cl & 1)
    v = (v & 0x000F) | (val << 4);
  else
    v = (v & 0xF000) | (val & 0x0FFF);
  *(uint16_t *)(raw_fat + off) = v;
}

static void format_fname(const char *in, char *n8, char *e3) {
  for (int i = 0; i < 8; i++)
    n8[i] = ' ';
  for (int i = 0; i < 3; i++)
    e3[i] = ' ';
  int i = 0;
  for (; in[i] && in[i] != '.' && i < 8; i++)
    n8[i] = in[i];
  if (in[i] == '.') {
    i++;
    for (int j = 0; in[i] && j < 3; j++, i++)
      e3[j] = in[i];
  }
}

static bool fat12_read_file(const char *fname, uint8_t *buf, uint32_t max_size,
                            uint32_t *out_sz) {
  if (!load_dir(current_dir_cl))
    return false;
  DirEntry *de;
  if (resolve_file(fname, &de, NULL)) {
    if (de->attr & 0x10)
      return false;
    if (out_sz)
      *out_sz = de->size;
    uint16_t cl = de->cluster;
    uint32_t br = 0;
    if (!fat_read_sec(FAT12_BASE + fat_rsvd, raw_fat, fat_fatsz))
      return false;
    while (cl >= 2 && cl < 0xFF8) {
      uint32_t clba = FAT12_BASE + fat_data_lba + (cl - 2) * fat_spc;
      if (br >= max_size)
        break;
      for (int sc = 0; sc < fat_spc; sc++) {
        uint8_t sb[512];
        if (!ata_read(clba + sc, sb))
          return false;
        for (int b = 0; b < 512; b++) {
          if (br < max_size && br < de->size)
            buf[br++] = sb[b];
        }
      }
      cl = fat_get(cl);
    }
    if (br < max_size)
      buf[br] = 0;
    return true;
  }
  return false;
}

static void gen_sfn(const char *lfn, char *n8, char *e3) {
  for (int i = 0; i < 8; i++)
    n8[i] = ' ';
  for (int i = 0; i < 3; i++)
    e3[i] = ' ';
  int len = vslen(lfn);
  int ext_idx = -1;
  for (int i = len - 1; i > 0; i--)
    if (lfn[i] == '.') {
      ext_idx = i;
      break;
    }

  int n = 0;
  for (int i = 0; i < len && n < 6; i++) {
    if (i == ext_idx)
      break;
    char c = lfn[i];
    if (c >= 'a' && c <= 'z')
      c -= 32;
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
      n8[n++] = c;
  }
  if (ext_idx != -1) {
    int e = 0;
    for (int i = ext_idx + 1; i < len && e < 3; i++) {
      char c = lfn[i];
      if (c >= 'a' && c <= 'z')
        c -= 32;
      if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        e3[e++] = c;
    }
  }

  for (int rev = 1; rev <= 9; rev++) {
    n8[6] = '~';
    n8[7] = '0' + rev;
    bool conflict = false;
    DirEntry *de = (DirEntry *)cur_dir_buf;
    for (uint32_t i = 0; i < cur_dir_ents; i++, de++) {
      if (!de->name[0])
        break;
      if ((uint8_t)de->name[0] == 0xE5 || de->attr == 0x0F)
        continue;
      bool sm = true;
      for (int j = 0; j < 8; j++)
        if (de->name[j] != n8[j])
          sm = false;
      for (int j = 0; j < 3; j++)
        if (de->ext[j] != e3[j])
          sm = false;
      if (sm) {
        conflict = true;
        break;
      }
    }
    if (!conflict)
      break;
  }
}

static DirEntry *alloc_dir_slots(const char *fname, uint32_t *req_slots_out) {
  int len = vslen(fname);
  uint32_t req_slots = (len + 12) / 13;
  if (req_slots_out)
    *req_slots_out = req_slots;
  uint32_t total = req_slots + 1;

  uint32_t free_idx = 0xFFFFFFFF;
  uint32_t contig = 0;
  DirEntry *de = (DirEntry *)cur_dir_buf;
  for (uint32_t i = 0; i < cur_dir_ents; i++, de++) {
    if (de->name[0] == 0x00 || (uint8_t)de->name[0] == 0xE5) {
      if (contig == 0)
        free_idx = i;
      contig++;
      if (contig == total) {
        char n8[8], e3[3];
        gen_sfn(fname, n8, e3);
        uint8_t sfn[11];
        for (int k = 0; k < 8; k++)
          sfn[k] = n8[k];
        for (int k = 0; k < 3; k++)
          sfn[8 + k] = e3[k];
        uint8_t chksum = lfn_checksum(sfn);

        for (uint32_t s = req_slots; s > 0; s--) {
          LFNDirEntry *ld =
              (LFNDirEntry *)(cur_dir_buf + (free_idx + (req_slots - s)) * 32);
          ld->order = s | (s == req_slots ? 0x40 : 0x00);
          ld->attr = 0x0F;
          ld->type = 0x00;
          ld->checksum = chksum;
          ld->zero = 0x0000;
          int off = (s - 1) * 13;
          for (int k = 0; k < 5; k++)
            ld->name1[k] = (off + k < len)
                               ? fname[off + k]
                               : ((off + k == len) ? 0x0000 : 0xFFFF);
          for (int k = 0; k < 6; k++)
            ld->name2[k] = (off + 5 + k < len)
                               ? fname[off + 5 + k]
                               : ((off + 5 + k == len) ? 0x0000 : 0xFFFF);
          for (int k = 0; k < 2; k++)
            ld->name3[k] = (off + 11 + k < len)
                               ? fname[off + 11 + k]
                               : ((off + 11 + k == len) ? 0x0000 : 0xFFFF);
        }

        DirEntry *tde = (DirEntry *)(cur_dir_buf + (free_idx + req_slots) * 32);
        for (int k = 0; k < 8; k++)
          tde->name[k] = n8[k];
        for (int k = 0; k < 3; k++)
          tde->ext[k] = e3[k];
        tde->attr = 0;
        tde->cluster = 0;
        tde->size = 0;
        return tde;
      }
    } else {
      contig = 0;
    }
  }
  return NULL; // Место в папке закончилось
}

static bool fat12_write_file(const char *fname, const uint8_t *data,
                             uint32_t size) {
  if (!load_dir(current_dir_cl))
    return false;

  DirEntry *tde = NULL;
  if (resolve_file(fname, &tde, NULL)) {
    if (tde->attr & 0x10)
      return false;
    uint16_t cl = tde->cluster;
    if (!fat_read_sec(FAT12_BASE + fat_rsvd, raw_fat, fat_fatsz))
      return false;
    while (cl >= 2 && cl < 0xFF8) {
      uint16_t nxt = fat_get(cl);
      fat_set(cl, 0);
      cl = nxt;
    }
  } else {
    tde = alloc_dir_slots(fname, NULL);
    if (!tde)
      return false;
    if (!fat_read_sec(FAT12_BASE + fat_rsvd, raw_fat, fat_fatsz))
      return false;
  }

  uint32_t bpc = fat_spc * 512;
  uint32_t cn = (size + bpc - 1) / bpc;
  if (size == 0)
    cn = 0;

  uint16_t fcl = 0, lcl = 0;
  uint32_t dw = 0;
  for (uint32_t i = 0; i < cn; i++) {
    uint16_t free_cl = 0;
    for (uint16_t c = 2; c < 0xFF0; c++)
      if (fat_get(c) == 0) {
        free_cl = c;
        break;
      }
    if (!free_cl)
      return false;
    if (lcl == 0)
      fcl = free_cl;
    else
      fat_set(lcl, free_cl);
    fat_set(free_cl, 0xFFF);
    lcl = free_cl;

    uint8_t cbuf[4096];
    for (int b = 0; b < 4096; b++)
      cbuf[b] = 0;
    uint32_t n = size - dw;
    if (n > bpc)
      n = bpc;
    for (uint32_t b = 0; b < n; b++)
      cbuf[b] = data[dw + b];
    uint32_t clba = FAT12_BASE + fat_data_lba + (free_cl - 2) * fat_spc;
    if (!fat_write_sec(clba, cbuf, fat_spc))
      return false;
    dw += n;
  }

  tde->cluster = fcl;
  tde->size = size;
  for (int f = 0; f < fat_nfats; f++) {
    fat_write_sec(FAT12_BASE + fat_rsvd + f * fat_fatsz, raw_fat, fat_fatsz);
  }
  return save_dir(current_dir_cl);
}

static bool fat_mkdir(const char *fname) {
  if (!load_dir(current_dir_cl))
    return false;
  DirEntry *tde = NULL;
  if (resolve_file(fname, &tde, NULL))
    return false;

  tde = alloc_dir_slots(fname, NULL);
  if (!tde)
    return false;

  if (!fat_read_sec(FAT12_BASE + fat_rsvd, raw_fat, fat_fatsz))
    return false;

  uint16_t dcl = 0;
  for (uint16_t c = 2; c < 0xFF0; c++)
    if (fat_get(c) == 0) {
      dcl = c;
      break;
    }
  if (!dcl)
    return false;
  fat_set(dcl, 0xFFF);

  uint8_t dbuf[512 * fat_spc];
  for (int i = 0; i < 512 * fat_spc; i++)
    dbuf[i] = 0;

  DirEntry *dot = (DirEntry *)dbuf;
  for (int j = 0; j < 11; j++)
    dot->name[j] = ' ';
  dot->name[0] = '.';
  dot->attr = 0x10;
  dot->cluster = dcl;

  DirEntry *dotdot = dot + 1;
  for (int j = 0; j < 11; j++)
    dotdot->name[j] = ' ';
  dotdot->name[0] = '.';
  dotdot->name[1] = '.';
  dotdot->attr = 0x10;
  dotdot->cluster = current_dir_cl;

  uint32_t clba = FAT12_BASE + fat_data_lba + (dcl - 2) * fat_spc;
  if (!fat_write_sec(clba, dbuf, fat_spc))
    return false;

  tde->cluster = dcl;
  tde->attr = 0x10;
  tde->size = 0;
  for (int f = 0; f < fat_nfats; f++) {
    fat_write_sec(FAT12_BASE + fat_rsvd + f * fat_fatsz, raw_fat, fat_fatsz);
  }
  return save_dir(current_dir_cl);
}

static bool fat_rm(const char *fname) {
  if (!load_dir(current_dir_cl))
    return false;
  DirEntry *de;
  uint32_t idx;
  if (resolve_file(fname, &de, &idx)) {
    if (de->attr & 0x10)
      return false;
    uint16_t cl = de->cluster;
    if (!fat_read_sec(FAT12_BASE + fat_rsvd, raw_fat, fat_fatsz))
      return false;
    while (cl >= 2 && cl < 0xFF8) {
      uint16_t nxt = fat_get(cl);
      fat_set(cl, 0);
      cl = nxt;
    }

    de->name[0] = 0xE5;
    for (int k = idx - 1; k >= 0; k--) {
      DirEntry *pd = ((DirEntry *)cur_dir_buf) + k;
      if (pd->attr == 0x0F)
        pd->name[0] = 0xE5;
      else
        break;
    }

    for (int f = 0; f < fat_nfats; f++) {
      fat_write_sec(FAT12_BASE + fat_rsvd + f * fat_fatsz, raw_fat, fat_fatsz);
    }
    return save_dir(current_dir_cl);
  }
  return false;
}

static bool fat_rmdir(const char *fname) {
  if (!load_dir(current_dir_cl))
    return false;
  DirEntry *de;
  uint32_t idx;
  if (resolve_file(fname, &de, &idx)) {
    if (!(de->attr & 0x10))
      return false;
    if (fname[0] == '.')
      return false;

    uint16_t cl = de->cluster;
    bool is_empty = true;
    uint16_t ccl = cl;
    while (ccl >= 2 && ccl < 0xFF8) {
      uint32_t clba = FAT12_BASE + fat_data_lba + (ccl - 2) * fat_spc;
      for (int sc = 0; sc < fat_spc; sc++) {
        uint8_t sec_buf[512];
        if (!ata_read(clba + sc, sec_buf))
          return false;
        DirEntry *sub_de = (DirEntry *)sec_buf;
        for (int e = 0; e < 16; e++, sub_de++) {
          if (sub_de->name[0] == 0x00)
            break;
          if ((uint8_t)sub_de->name[0] == 0xE5)
            continue;
          if (sub_de->name[0] != '.') {
            is_empty = false;
            break;
          }
        }
        if (!is_empty)
          break;
      }
      if (!is_empty)
        break;
      ccl = fat_get(ccl);
    }
    if (!is_empty)
      return false;

    ccl = cl;
    if (!fat_read_sec(FAT12_BASE + fat_rsvd, raw_fat, fat_fatsz))
      return false;
    while (ccl >= 2 && ccl < 0xFF8) {
      uint16_t nxt = fat_get(ccl);
      fat_set(ccl, 0);
      ccl = nxt;
    }

    de->name[0] = 0xE5;
    for (int k = idx - 1; k >= 0; k--) {
      DirEntry *pd = ((DirEntry *)cur_dir_buf) + k;
      if (pd->attr == 0x0F)
        pd->name[0] = 0xE5;
      else
        break;
    }

    for (int f = 0; f < fat_nfats; f++) {
      fat_write_sec(FAT12_BASE + fat_rsvd + f * fat_fatsz, raw_fat, fat_fatsz);
    }
    return save_dir(current_dir_cl);
  }
  return false;
}

static bool fat12_cd(const char *fname) {
  if (fname[0] == 0 || (fname[0] == '/' && fname[1] == 0)) {
    current_dir_cl = 0;
    vscpy(current_path, "/", 256);
    return true;
  }
  if (!load_dir(current_dir_cl))
    return false;

  DirEntry *de;
  if (resolve_file(fname, &de, NULL)) {
    if (!(de->attr & 0x10))
      return false;
    current_dir_cl = de->cluster;
    if (current_dir_cl == 0) {
      vscpy(current_path, "/", 256);
    } else {
      if (fname[0] == '.' && fname[1] == '.') {
        int len = vslen(current_path);
        if (len > 1) {
          for (int j = len - 1; j > 0; j--)
            if (current_path[j] == '/') {
              current_path[j] = 0;
              break;
            }
          if (current_path[0] == 0)
            vscpy(current_path, "/", 256);
        }
      } else if (fname[0] != '.') {
        int l = vslen(current_path);
        if (current_path[l - 1] != '/') {
          current_path[l] = '/';
          current_path[l + 1] = 0;
          l++;
        }
        for (int k = 0; k < 250; k++) {
          if (fname[k] && fname[k] != ' ' && fname[k] != '/') {
            current_path[l++] = fname[k];
          } else
            break;
        }
        current_path[l] = 0;
      }
    }
    return true;
  }
  return false;
}

static void fat12_ls(void) {
  if (!load_dir(current_dir_cl))
    return;
  bool any = false;
  char lfn_buf[256];
  for (int i = 0; i < 256; i++)
    lfn_buf[i] = 0;
  uint8_t checksum = 0;
  bool gathering = false;

  DirEntry *de = (DirEntry *)cur_dir_buf;
  for (uint32_t i = 0; i < cur_dir_ents; i++, de++) {
    if (!de->name[0])
      break;
    if ((uint8_t)de->name[0] == 0xE5) {
      gathering = false;
      continue;
    }

    if (de->attr == 0x0F) {
      LFNDirEntry *ld = (LFNDirEntry *)de;
      if (ld->order & 0x40) {
        gathering = true;
        for (int k = 0; k < 256; k++)
          lfn_buf[k] = 0;
        checksum = ld->checksum;
      } else if (!gathering || checksum != ld->checksum) {
        gathering = false;
        continue;
      }
      int seqn = (ld->order & 0x3F) - 1;
      if (seqn >= 0 && seqn < 20) {
        int off = seqn * 13;
        for (int k = 0; k < 5; k++)
          lfn_buf[off + k] = (char)(ld->name1[k] & 0xFF);
        for (int k = 0; k < 6; k++)
          lfn_buf[off + 5 + k] = (char)(ld->name2[k] & 0xFF);
        for (int k = 0; k < 2; k++)
          lfn_buf[off + 11 + k] = (char)(ld->name3[k] & 0xFF);
      }
      continue;
    }

    if (de->attr & 0x08) {
      gathering = false;
      continue;
    } // Пропускаем метку тома
    if (de->name[0] == '.') {
      gathering = false;
      continue;
    } // Пропускаем . и .. для чистоты списка

    if (de->attr & 0x10)
      vga_setc(VGA_COLOR_LIGHT_BLUE);
    else
      vga_setc(VGA_COLOR_LIGHT_GREEN);
    vga_puts("  ");

    bool printed_lfn = false;
    if (gathering && checksum == lfn_checksum((const uint8_t *)de->name)) {
      for (int m = 0; m < 256; m++)
        if (lfn_buf[m] == (char)0xFF)
          lfn_buf[m] = 0;
      if (lfn_buf[0]) {
        vga_puts(lfn_buf);
        printed_lfn = true;
      }
    }
    gathering = false;

    if (!printed_lfn) {
      for (int j = 0; j < 8 && de->name[j] != ' '; j++)
        vga_putc(de->name[j]);
      if (de->ext[0] != ' ') {
        vga_putc('.');
        for (int j = 0; j < 3 && de->ext[j] != ' '; j++)
          vga_putc(de->ext[j]);
      }
    }

    if (de->attr & 0x10)
      vga_puts("  [DIR]\n");
    else {
      vga_puts("  ");
      vga_putdec(de->size);
      vga_puts(" B\n");
    }
    any = true;
  }
  if (!any)
    vga_puts("  (empty)\n");
}

static void fat12_cat(const char *fname) {
  uint8_t buf[5120];
  uint32_t sz = 0;
  if (fat12_read_file(fname, buf, sizeof(buf), &sz)) {
    vga_putc('\n');
    for (uint32_t i = 0; i < sz; i++) {
      if (buf[i] >= 32 || buf[i] == '\n' || buf[i] == '\r' || buf[i] == '\t')
        vga_putc(buf[i]);
    }
    vga_putc('\n');
  } else {
    vga_puts("  File not found or read error.\n");
  }
}
/* =========================================================  D4RVIM (ТЕКСТОВЫЙ
 * РЕДАКТОР)
 * ========================================================= */
/* Константы буфера — держим маленькими, чтобы влезть в 50 КБ ядра */
#define VMAX_LINES 100
#define VMAX_COLS 79     /* символов в строке, не считая '\0' */
#define VROWS 23         /* видимых строк на экране (1..23) */
#define EDIT_BUF_SZ 5120 /* плоский буфер ввода/вывода */
static uint8_t edit_buf[EDIT_BUF_SZ];

/* Состояния Vim */
#define VM_NORMAL 0
#define VM_INSERT 1
#define VM_CMD 2
#define VM_SEARCH 3

static char vbuf[VMAX_LINES][VMAX_COLS + 1]; /* буфер строк      */
static int vnlines;                          /* количество строк  */
static int vrow, vcol;                       /* курсор (строка, колонка) */
static int vtop;                             /* первая видимая строка */
static int vmode;                            /* текущий режим       */
static char vcmd[64];
static int vclen; /* команда / поиск   */
static char vsrch[32];
static int vsrchlen; /* последняя поисковая строка */
static char vmsg[64];
static bool vmsgerr; /* сообщение в статус-баре     */
static char vcur_fname[32];
static char vprev;  /* для комбинаций из 2 клавиш   */
static bool vdirty; /* есть несохраненные изменения    */
/* 1-уровневый undo */
static char vundo[VMAX_LINES][VMAX_COLS + 1];
static int vundo_n, vundo_r, vundo_c;
static bool vundo_ok;

/* ---- помощники для строк (без libc) ---- */
static int vslen(const char *s) {
  int n = 0;
  while (s[n])
    n++;
  return n;
}
static void vscpy(char *d, const char *s, int m) {
  int i = 0;
  while (i < m - 1 && s[i]) {
    d[i] = s[i];
    i++;
  }
  d[i] = 0;
}
static void vsmv(char *d, const char *s, int n) {
  if (d < s) {
    for (int i = 0; i < n; i++)
      d[i] = s[i];
  } else {
    for (int i = n - 1; i >= 0; i--)
      d[i] = s[i];
  }
}
static void vsclr(char *s) { s[0] = 0; }

/* ---- сохранение/откат undo ---- */
static void vsave_undo(void) {
  for (int i = 0; i < vnlines; i++)
    vscpy(vundo[i], vbuf[i], VMAX_COLS + 1);
  vundo_n = vnlines;
  vundo_r = vrow;
  vundo_c = vcol;
  vundo_ok = true;
}

/* ---- ограничение курсора + скролл ---- */
static void vclamp(void) {
  if (vrow < 0)
    vrow = 0;
  if (vnlines < 1)
    vnlines = 1;
  if (vrow >= vnlines)
    vrow = vnlines - 1;
  int llen = vslen(vbuf[vrow]);
  int maxcol = (vmode == VM_INSERT) ? llen : (llen > 0 ? llen - 1 : 0);
  if (vcol < 0)
    vcol = 0;
  if (vcol > maxcol)
    vcol = maxcol;
  if (vrow < vtop)
    vtop = vrow;
  if (vrow >= vtop + VROWS)
    vtop = vrow - VROWS + 1;
  if (vtop < 0)
    vtop = 0;
}

/* ---- прямая запись в VGA (в обход vga_putc, чтобы не было лишнего скролла)
 * ---- */
static void vpc(int r, int c, char ch, uint8_t a) {
  if (r < 0 || r >= VGA_ROWS || c < 0 || c >= VGA_COLS)
    return;
  VGA_TEXT[r * VGA_COLS + c] = (uint16_t)a << 8 | (uint8_t)ch;
}
static void vpr(int r, int c, const char *s, uint8_t a) {
  for (int i = 0; s[i] && c + i < VGA_COLS; i++)
    vpc(r, c + i, s[i], a);
}
static void vfr(int r, char ch, uint8_t a) {
  for (int i = 0; i < VGA_COLS; i++)
    vpc(r, i, ch, a);
}

static void vpint(int r, int c, int n, uint8_t a) {
  char b[12];
  int i = 0;
  if (n == 0) {
    vpc(r, c, '0', a);
    return;
  }
  while (n > 0) {
    b[i++] = '0' + n % 10;
    n /= 10;
  }
  for (int j = i - 1; j >= 0; j--)
    vpc(r, c++, b[j], a);
}

/* ---- отрисовка всего экрана ---- */
static void vim_render(void) {
  /* строки 0..22: текст */
  for (int r = 0; r < VROWS; r++) {
    int ln = vtop + r, sr = r;
    vfr(sr, ' ', 0x07);
    if (ln < vnlines) {
      const char *line = vbuf[ln];
      for (int c = 0; line[c] && c < VGA_COLS; c++)
        vpc(sr, c, line[c], 0x07);
    } else {
      vpc(sr, 0, '~', 0x09); /* синяя тильда как в настоящем vim */
    }
  }

  /* строка 23: статус-бар (серый фон) */
  vfr(23, ' ', 0x70);
  vpr(23, 1, vcur_fname, 0x70);
  if (vdirty)
    vpr(23, 1 + vslen(vcur_fname), " [+]", 0x70);
  int sc = VGA_COLS - 14;
  vpint(23, sc, vrow + 1, 0x70);
  vpc(23, sc + 3, ',', 0x70);
  vpint(23, sc + 4, vcol + 1, 0x70);
  vpr(23, sc + 9, "All", 0x70);

  /* строка 24: командная строка (черный фон) */
  vfr(24, ' ', 0x07);
  if (vmode == VM_CMD) {
    vpc(24, 0, ':', 0x07);
    vpr(24, 1, vcmd, 0x07);
  } else if (vmode == VM_SEARCH) {
    vpc(24, 0, '/', 0x07);
    vpr(24, 1, vcmd, 0x07);
  } else {
    if (vmsg[0])
      vpr(24, 0, vmsg, vmsgerr ? 0x0C : 0x07); /* 0x0C = светло-красный */
    else if (vmode == VM_INSERT)
      vpr(24, 0, "-- INSERT --", 0x07);
    else
      vpr(24, 0, "", 0x07);
  }

  /* аппаратный курсор */
  int cr, cc;
  if (vmode == VM_CMD || vmode == VM_SEARCH) {
    cr = 24;
    cc = 1 + vclen;
  } else {
    cr = vrow - vtop;
    cc = vcol;
    if (cr < 0)
      cr = 0;
    if (cr >= VROWS)
      cr = VROWS - 1;
  }
  uint16_t hw = (uint16_t)(cr * VGA_COLS + cc);
  outb(0x3D4, 14);
  outb(0x3D5, hw >> 8);
  outb(0x3D4, 15);
  outb(0x3D5, hw & 0xFF);
}

/* ---- чтение «сырой» клавиши (возвращает 0xE0xx для расширенных) ---- */
static uint16_t vim_key(void) {
  for (;;) {
    while (kb_head == kb_tail)
      __asm__ volatile("hlt");
    uint8_t sc = kb_buffer[kb_tail];
    kb_tail = (kb_tail + 1) % KB_BUF_SIZE;

    if (sc == 0x2A || sc == 0x36)
      continue; /* нажатие shift (make-код) */
    if (sc == 0xAA || sc == 0xB6)
      continue; /* отпускание shift (break-код) */
    if (sc == 0x1D)
      continue; /* нажатие ctrl           */
    if (sc == 0x9D)
      continue; /* отпускание ctrl         */

    if (sc == 0xE0) {
      while (kb_head == kb_tail)
        __asm__ volatile("hlt");
      uint8_t s2 = kb_buffer[kb_tail];
      kb_tail = (kb_tail + 1) % KB_BUF_SIZE;
      if (s2 & 0x80)
        continue;
      return 0xE000 | s2;
    }
    if (sc & 0x80)
      continue;
    return sc;
  }
}

/* ---- работа с диском ---- */
static void vsave_disk(void) {
  uint8_t *flat = edit_buf;
  int pos = 0;
  for (int i = 0; i < vnlines && pos < EDIT_BUF_SZ - 2; i++) {
    for (int j = 0; vbuf[i][j] && pos < EDIT_BUF_SZ - 2; j++)
      flat[pos++] = vbuf[i][j];
    if (i < vnlines - 1)
      flat[pos++] = '\n';
  }
  flat[pos] = 0;
  bool ok = fat12_write_file(vcur_fname, flat, (uint32_t)pos);
  vmsgerr = !ok;
  vscpy(vmsg, ok ? "written" : "WRITE FAILED", 64);
  if (ok)
    vdirty = false;
}
static void vload_disk(void) {
  uint8_t *flat = edit_buf;
  flat[0] = 0;
  uint32_t fsize = 0;
  if (!fat12_read_file(vcur_fname, flat, EDIT_BUF_SZ, &fsize)) {
    vnlines = 1;
    vbuf[0][0] = 0;
    vrow = 0;
    vcol = 0;
    vtop = 0;
    vdirty = false;
    vmsgerr = false;
    vscpy(vmsg, "New file", 64);
    return;
  }
  flat[EDIT_BUF_SZ - 1] = 0; /* ensure safety */
  vnlines = 0;
  vrow = 0;
  vcol = 0;
  vtop = 0;
  int p = 0, ll = 0;
  while (flat[p] && vnlines < VMAX_LINES) {
    if (flat[p] == '\r') {
      p++;
      continue;
    }
    if (flat[p] == '\n') {
      vbuf[vnlines][ll] = 0;
      vnlines++;
      ll = 0;
    } else if (ll < VMAX_COLS) {
      vbuf[vnlines][ll++] = flat[p];
    }
    p++;
  }
  if (ll > 0 || vnlines == 0) {
    vbuf[vnlines][ll] = 0;
    vnlines++;
  }
  vdirty = false;
  vmsgerr = false;
  vscpy(vmsg, "loaded from disk", 64);
}

/* ---- операции редактирования ---- */
static void vdelchar(void) {
  char *ln = vbuf[vrow];
  int l = vslen(ln);
  if (l == 0)
    return;
  vsave_undo();
  vdirty = true;
  if (vcol >= l)
    vcol = l > 0 ? l - 1 : 0;
  vsmv(ln + vcol, ln + vcol + 1, l - vcol);
  int nl = vslen(ln);
  if (vcol >= nl && vcol > 0)
    vcol = nl > 0 ? nl - 1 : 0;
}
static void vdelline(void) {
  vsave_undo();
  vdirty = true;
  for (int i = vrow; i < vnlines - 1; i++)
    vscpy(vbuf[i], vbuf[i + 1], VMAX_COLS + 1);
  vnlines--;
  if (vnlines < 1) {
    vbuf[0][0] = 0;
    vnlines = 1;
  }
  vclamp();
}
static void vinsert(char c) {
  vsave_undo();
  vdirty = true;
  if (c == '\n') {
    if (vnlines >= VMAX_LINES)
      return;
    char *cur = vbuf[vrow];
    int l = vslen(cur);
    for (int i = vnlines; i > vrow + 1; i--)
      vscpy(vbuf[i], vbuf[i - 1], VMAX_COLS + 1);
    vscpy(vbuf[vrow + 1], cur + vcol, VMAX_COLS + 1 - vcol);
    cur[vcol] = 0;
    vnlines++;
    vrow++;
    vcol = 0;
  } else {
    char *ln = vbuf[vrow];
    int l = vslen(ln);
    if (l >= VMAX_COLS)
      return;
    vsmv(ln + vcol + 1, ln + vcol, l - vcol + 1);
    ln[vcol] = c;
    vcol++;
  }
}
static void vbackspace(void) {
  if (vcol > 0) {
    char *ln = vbuf[vrow];
    int l = vslen(ln);
    vsmv(ln + vcol - 1, ln + vcol, l - vcol + 1);
    vcol--;
    vdirty = true;
  } else if (vrow > 0) {
    vsave_undo();
    vdirty = true;
    char *pr = vbuf[vrow - 1];
    int pl = vslen(pr);
    char *cur = vbuf[vrow];
    vscpy(pr + pl, cur, VMAX_COLS - pl);
    for (int i = vrow; i < vnlines - 1; i++)
      vscpy(vbuf[i], vbuf[i + 1], VMAX_COLS + 1);
    vnlines--;
    vrow--;
    vcol = pl;
  }
}
static void vopen_below(void) {
  vsave_undo();
  if (vnlines >= VMAX_LINES)
    return;
  for (int i = vnlines; i > vrow + 1; i--)
    vscpy(vbuf[i], vbuf[i - 1], VMAX_COLS + 1);
  vbuf[vrow + 1][0] = 0;
  vnlines++;
  vrow++;
  vcol = 0;
  vdirty = true;
  vmode = VM_INSERT;
  vsclr(vmsg);
}
static void vopen_above(void) {
  vsave_undo();
  if (vnlines >= VMAX_LINES)
    return;
  for (int i = vnlines; i > vrow; i--)
    vscpy(vbuf[i], vbuf[i - 1], VMAX_COLS + 1);
  vbuf[vrow][0] = 0;
  vnlines++;
  vcol = 0;
  vdirty = true;
  vmode = VM_INSERT;
  vsclr(vmsg);
}
static void vsearch_next(void) {
  if (!vsrchlen) {
    vmsgerr = true;
    vscpy(vmsg, "No search string", 64);
    return;
  }
  for (int li = vrow; li < vnlines; li++) {
    int start = (li == vrow) ? vcol + 1 : 0;
    const char *ln = vbuf[li];
    int ll = vslen(ln);
    for (int ci = start; ci <= ll - vsrchlen; ci++) {
      bool m = true;
      for (int k = 0; k < vsrchlen && m; k++)
        if (ln[ci + k] != vsrch[k])
          m = false;
      if (m) {
        vrow = li;
        vcol = ci;
        vclamp();
        vmsgerr = false;
        vsclr(vmsg);
        return;
      }
    }
  }
  /* wrap */
  for (int li = 0; li < vrow; li++) {
    const char *ln = vbuf[li];
    int ll = vslen(ln);
    for (int ci = 0; ci <= ll - vsrchlen; ci++) {
      bool m = true;
      for (int k = 0; k < vsrchlen && m; k++)
        if (ln[ci + k] != vsrch[k])
          m = false;
      if (m) {
        vrow = li;
        vcol = ci;
        vclamp();
        vmsgerr = false;
        vscpy(vmsg, "search wrapped", 64);
        return;
      }
    }
  }
  vmsgerr = true;
  vscpy(vmsg, "Pattern not found", 64);
}
static void vsearch_prev(void) {
  if (!vsrchlen) {
    vmsgerr = true;
    vscpy(vmsg, "No search string", 64);
    return;
  }
  /* Поиск назад от текущей позиции */
  for (int li = vrow; li >= 0; li--) {
    const char *ln = vbuf[li];
    int ll = vslen(ln);
    int end = (li == vrow) ? vcol - 1 : ll - vsrchlen;
    for (int ci = end; ci >= 0; ci--) {
      bool m = true;
      for (int k = 0; k < vsrchlen && m; k++)
        if (ln[ci + k] != vsrch[k])
          m = false;
      if (m) {
        vrow = li;
        vcol = ci;
        vclamp();
        vmsgerr = false;
        vsclr(vmsg);
        return;
      }
    }
  }
  /* wrap */
  for (int li = vnlines - 1; li > vrow; li--) {
    const char *ln = vbuf[li];
    int ll = vslen(ln);
    for (int ci = ll - vsrchlen; ci >= 0; ci--) {
      bool m = true;
      for (int k = 0; k < vsrchlen && m; k++)
        if (ln[ci + k] != vsrch[k])
          m = false;
      if (m) {
        vrow = li;
        vcol = ci;
        vclamp();
        vmsgerr = false;
        vscpy(vmsg, "search wrapped", 64);
        return;
      }
    }
  }
  vmsgerr = true;
  vscpy(vmsg, "Pattern not found", 64);
}
static bool vexec_cmd(void) {
  char *c = vcmd;
  bool save = false, quit = false, force = false;
  if (c[0] == 'w' && c[1] == 'q') {
    save = true;
    quit = true;
  } else if (c[0] == 'x') {
    save = true;
    quit = true;
  } else if (c[0] == 'w') {
    save = true;
  } else if (c[0] == 'q' && c[1] == '!') {
    quit = true;
    force = true;
  } else if (c[0] == 'q') {
    quit = true;
  } else if (c[0] >= '1' && c[0] <= '9') {
    int n = 0;
    for (int i = 0; c[i] >= '0' && c[i] <= '9'; i++)
      n = n * 10 + c[i] - '0';
    vrow = n - 1;
    vclamp();
    vsclr(vmsg);
    return false;
  } else {
    vmsgerr = true;
    vscpy(vmsg, "Unknown command", 64);
    return false;
  }
  if (save)
    vsave_disk();
  if (quit) {
    if (vdirty && !force) {
      vmsgerr = true;
      vscpy(vmsg, "Unsaved changes! :q! to force", 64);
      return false;
    }
    return true;
  }
  return false;
}

/* ---- точка входа в редактор ---- */
static void cmd_edit(const char *fname) {
  if (!fname || !fname[0]) {
    vscpy(vcur_fname, "UNNAMED.TXT", 32);
  } else {
    int len = vslen(fname);
    if (len > 31) len = 31;
    for (int i = 0; i < len; i++)
      vcur_fname[i] = fname[i];
    vcur_fname[len] = 0;
  }
  vload_disk();
  vmode = VM_NORMAL;
  vdirty = false;
  vprev = 0;
  vundo_ok = false;
  vsrchlen = 0;
  vsrch[0] = 0;
  vclen = 0;
  vcmd[0] = 0;
  vscpy(vmsg, ":w save | :q quit | i insert | ESC back | / search", 64);

  delay_ms(100);
  while (kb_head != kb_tail) {
    kb_tail = (kb_tail + 1) % KB_BUF_SIZE;
  } /* очищаем буфер клавиатуры подчистую */

  for (;;) {
    vim_render();
    uint16_t key = vim_key();
    char c = 0;
    uint8_t sc = (uint8_t)(key & 0xFF);
    if (key < 0x100 && sc < sizeof(sc_map)) {
      c = shift_pressed ? sc_map_shift[sc] : sc_map[sc];
    }

    /* === Режим КОМАНД / ПОИСКА === */
    if (vmode == VM_CMD || vmode == VM_SEARCH) {
      if (sc == 0x01) {
        vmode = VM_NORMAL;
        vclen = 0;
        vsclr(vmsg);
        continue;
      }
      if (c == '\b' && vclen > 0) {
        vcmd[--vclen] = 0;
        continue;
      }
      if (c == '\n' || sc == 0x1C) {
        vcmd[vclen] = 0;
        vclen = 0;
        if (vmode == VM_SEARCH) {
          vscpy(vsrch, vcmd, 32);
          vsrchlen = vslen(vsrch);
          vmode = VM_NORMAL;
          vsearch_next();
        } else {
          vmode = VM_NORMAL;
          if (vexec_cmd())
            break;
        }
        continue;
      }
      if (c && c != '\b' && c != '\t' && vclen < 62) {
        vcmd[vclen++] = c;
        vcmd[vclen] = 0;
      }
      continue;
    }

    /* === Режим ВСТАВКИ === */
    if (vmode == VM_INSERT) {
      if (sc == 0x01 || c == '\x1B') {
        vmode = VM_NORMAL;
        if (vcol > 0)
          vcol--;
        vclamp();
        vsclr(vmsg);
        continue;
      }
      if (c == '\b' || sc == 0x0E) {
        vbackspace();
        vclamp();
        continue;
      }
      if (key == 0xE048) {
        vrow--;
        vclamp();
        continue;
      } /* up    */
      if (key == 0xE050) {
        vrow++;
        vclamp();
        continue;
      } /* down  */
      if (key == 0xE04B) {
        vcol--;
        vclamp();
        continue;
      } /* left  */
      if (key == 0xE04D) {
        vcol++;
        vclamp();
        continue;
      } /* right */
      if (key == 0xE047) {
        vcol = 0;
        continue;
      } /* home  */
      if (key == 0xE04F) {
        vcol = vslen(vbuf[vrow]);
        continue;
      } /* end */
      if (c == '\n' || sc == 0x1C) {
        vinsert('\n');
        vclamp();
        continue;
      }
      if (c && c >= 32) {
        vinsert(c);
        vclamp();
        continue;
      }
      continue;
    }

    /* === NORMAL режим (навигация) === */
    vsclr(vmsg);
    if (key == 0xE048) {
      vrow--;
      vprev = 0;
      vclamp();
      continue;
    } /* вверх    */
    if (key == 0xE050) {
      vrow++;
      vprev = 0;
      vclamp();
      continue;
    } /* вниз  */
    if (key == 0xE04B) {
      vcol--;
      vprev = 0;
      vclamp();
      continue;
    } /* влево  */
    if (key == 0xE04D) {
      vcol++;
      vprev = 0;
      vclamp();
      continue;
    } /* вправо */
    if (key == 0xE047) {
      vcol = 0;
      continue;
    } /* home */
    if (key == 0xE04F) {
      int l = vslen(vbuf[vrow]);
      vcol = l > 0 ? l - 1 : 0;
      continue;
    } /* end */
    if (key == 0xE049) {
      vrow -= VROWS;
      vprev = 0;
      vclamp();
      continue;
    } /* pgup */
    if (key == 0xE051) {
      vrow += VROWS;
      vprev = 0;
      vclamp();
      continue;
    } /* pgdn */
    if (!c) {
      vprev = 0;
      continue;
    }

    /* комбинации из двух клавиш */
    if (vprev == 'd' && c == 'd') {
      vprev = 0;
      vdelline();
      continue;
    }
    if (vprev == 'g' && c == 'g') {
      vprev = 0;
      vrow = 0;
      vcol = 0;
      vclamp();
      continue;
    }
    if (vprev == 'Z' && c == 'Z') {
      vsave_disk();
      break;
    }
    vprev = c;

    switch (c) {
    /* Навигация */
    case 'h':
      vcol--;
      vclamp();
      vprev = 0;
      break;
    case 'j':
      vrow++;
      vclamp();
      vprev = 0;
      break;
    case 'k':
      vrow--;
      vclamp();
      vprev = 0;
      break;
    case 'l':
      vcol++;
      vclamp();
      vprev = 0;
      break;
    case '0':
      vcol = 0;
      vprev = 0;
      break;
    case '$': { /* в конец строки */
      int l = vslen(vbuf[vrow]);
      vcol = l > 0 ? l - 1 : 0;
      vprev = 0;
    } break;
    case 'G':
      vrow = vnlines - 1;
      vcol = 0;
      vclamp();
      vprev = 0;
      break;
    case 'w': { /* слово вперед */
      char *ln = vbuf[vrow];
      int l = vslen(ln);
      while (vcol < l && ln[vcol] != ' ')
        vcol++;
      while (vcol < l && ln[vcol] == ' ')
        vcol++;
      if (vcol >= l && vrow < vnlines - 1) {
        vrow++;
        vcol = 0;
      }
      vclamp();
      vprev = 0;
    } break;
    case 'b': { /* слово назад */
      if (vcol > 0)
        vcol--;
      char *ln = vbuf[vrow];
      while (vcol > 0 && ln[vcol] == ' ')
        vcol--;
      while (vcol > 0 && ln[vcol - 1] != ' ')
        vcol--;
      vclamp();
      vprev = 0;
    } break;
    /* Переход в режим вставки */
    case 'i':
      vmode = VM_INSERT;
      vprev = 0;
      break;
    case 'I':
      vcol = 0;
      vmode = VM_INSERT;
      vprev = 0;
      break;
    case 'a': {
      int l = vslen(vbuf[vrow]);
      vcol = (vcol < l) ? vcol + 1 : l;
      vmode = VM_INSERT;
      vprev = 0;
    } break;
    case 'A':
      vcol = vslen(vbuf[vrow]);
      vmode = VM_INSERT;
      vprev = 0;
      break;
    case 'o':
      vopen_below();
      vprev = 0;
      break;
    case 'O':
      vopen_above();
      vprev = 0;
      break;
    /* Редактирование */
    case 'x':
      vdelchar();
      vclamp();
      vprev = 0;
      break;
    case 'u':
      if (vundo_ok) {
        for (int i = 0; i < vundo_n; i++)
          vscpy(vbuf[i], vundo[i], VMAX_COLS + 1);
        vnlines = vundo_n;
        vrow = vundo_r;
        vcol = vundo_c;
        vundo_ok = false;
        vdirty = true;
        vscpy(vmsg, "1 change undone", 64);
      } else
        vscpy(vmsg, "Already at oldest change", 64);
      vprev = 0;
      break;
    /* Работа с диском */
    case 'r' - 'r' + 18: /* Ctrl+R placeholder */
      vprev = 0;
      break;
    /* Режимы */
    case ':':
      vmode = VM_CMD;
      vclen = 0;
      vcmd[0] = 0;
      vprev = 0;
      break;
    case '/':
      vmode = VM_SEARCH;
      vclen = 0;
      vcmd[0] = 0;
      vprev = 0;
      break;
    case 'n':
      vsearch_next();
      vprev = 0;
      break;
    case 'N': {
      vsearch_prev();
      vprev = 0;
    } break;
    default:
      break;
    }
  }
  vga_clear(VGA_COLOR_LIGHT_GREEN);
  draw_header();
  ty = 1;
  vga_puts("  [D4rvim closed]\n\n");
}

/* =========================================================  КАЛЬКУЛЯТОР
 * ========================================================= */
static uint32_t parse_num(const char **p) {
  while (**p == ' ')
    (*p)++;
  uint32_t n = 0;
  while (**p >= '0' && **p <= '9') {
    n = n * 10 + (**p - '0');
    (*p)++;
  }
  return n;
}
static void cmd_calc(const char *arg) {
  const char *p = arg;
  while (*p == ' ')
    p++;
  bool neg = (*p == '-');
  if (neg)
    p++;
  int32_t a = (int32_t)parse_num(&p);
  if (neg)
    a = -a;
  char op = *p;
  if (op)
    p++;
  int32_t b = (int32_t)parse_num(&p);
  int32_t r;
  if (op == '+')
    r = a + b;
  else if (op == '-')
    r = a - b;
  else if (op == '*')
    r = a * b;
  else if (op == '/') {
    if (!b) {
      vga_puts("  Error: division by zero\n");
      return;
    }
    r = a / b;
  } else {
    vga_puts("  Usage: calc N+M  (+ - * /)\n");
    return;
  }
  vga_puts("  Result: ");
  if (r < 0) {
    vga_putc('-');
    r = -r;
  }
  vga_putdec((uint32_t)r);
  vga_putc('\n');
}

/* =========================================================  HEXDUMP (ПРОСМОТР
 * ПАМЯТИ)
 * ========================================================= */
static void cmd_hexdump(const char *arg) {
  uint32_t addr = 0x10000; /* по умолчанию: начало ядра */
  if (*arg) {
    const char *p = arg;
    while (*p == ' ')
      p++;
    addr = 0;
    while ((*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'F') ||
           (*p >= 'a' && *p <= 'f')) {
      uint8_t d;
      if (*p >= '0' && *p <= '9')
        d = *p - '0';
      else if (*p >= 'a')
        d = *p - 'a' + 10;
      else
        d = *p - 'A' + 10;
      addr = addr * 16 + d;
      p++;
    }
  }
  vga_puts("\n  Address    00 01 02 03 04 05 06 07  08 09 0A 0B 0C 0D 0E 0F\n");
  vga_puts(
      "  -----------------------------------------------------------------\n");
  for (int row = 0; row < 4; row++) {
    vga_puts("  0x");
    vga_puthex(addr + row * 16);
    vga_puts("  ");
    const uint8_t *p = (const uint8_t *)(uintptr_t)(addr + row * 16);
    for (int i = 0; i < 16; i++) {
      char hi =
          ((p[i] >> 4) < 10) ? ('0' + (p[i] >> 4)) : ('A' + (p[i] >> 4) - 10);
      char lo = ((p[i] & 0xF) < 10) ? ('0' + (p[i] & 0xF))
                                    : ('A' + (p[i] & 0xF) - 10);
      vga_putc(hi);
      vga_putc(lo);
      vga_putc(' ');
      if (i == 7)
        vga_putc(' ');
    }
    vga_putc('\n');
  }
  vga_putc('\n');
}

/* =========================================================  ШУТОЧНЫЕ КОМАНДЫ
 * (ПАСХАЛКИ)
 * ========================================================= */
static void cmd_hack(void) {
  vga_puts("\n");
  slow_puts("  [*] Initiating D4rkOS hack module...\n", 8);
  slow_puts("  [*] Bypassing firewall......... ", 6);
  progress_bar(20, 40);
  delay_ms(200);
  slow_puts("  [*] NASA access... ", 6);
  progress_bar(20, 40);
  delay_ms(200);
  slow_puts("  [*] Hacking satellites... ", 6);
  progress_bar(20, 40);
  delay_ms(500);
  vga_setc(VGA_COLOR_LIGHT_RED);
  slow_puts("  [!] ACCESS DENIED. FBI is on the way.\n", 10);
  slow_puts("  [!] Try a VPN next time, pal.\n", 8);
  delay_ms(300);
  vga_setc(VGA_COLOR_LIGHT_GREEN);
  vga_putc('\n');
}

static void cmd_coffee(void) {
  vga_puts("\n");
  slow_puts("  [~] D4rkOS Coffee Maker v1.0\n", 6);
  vga_puts("  [~] Heating water...    ");
  progress_bar(12, 80);
  vga_puts("  [~] Grinding beans...    ");
  progress_bar(12, 80);
  vga_setc(VGA_COLOR_LIGHT_GREEN);
  vga_puts("  [OK] Coffee is ready!\n");
  vga_setc(VGA_COLOR_LIGHT_RED);
  vga_puts("  [!!] Error: mug not found. And anyway, I am a CPU.\n");
  delay_ms(200);
  vga_setc(VGA_COLOR_LIGHT_GREEN);
  vga_putc('\n');
}

static void cmd_matrix(void) {
  vga_puts("\n");
  slow_puts("  Wake up, Neo...\n", 30);
  delay_ms(500);
  slow_puts("  The Matrix has you...\n", 30);
  delay_ms(500);
  slow_puts("  Follow the white rabbit.\n\n", 30);
  delay_ms(500);
  /* Эффект дождя в текстовом режиме */
  const char *row = "10110100011010100110010110100001101011001010011010";
  for (int r = 0; r < 10; r++) {
    vga_puts("  ");
    for (int i = 0; row[i] && i < 40; i++) {
      vga_putc(row[i]);
      delay_ms(5);
    }
    vga_putc('\n');
  }
  delay_ms(300);
  vga_setc(VGA_COLOR_LIGHT_GREEN);
  slow_puts("\n  (16-bit ancestor retired. 32-bit kernel active.)\n", 6);
  vga_putc('\n');
}

static void cmd_sudo(void) {
  vga_puts("\n  Nice try. I have FAT12 now.\n");
  vga_puts("  But rm -rf / still won't work.\n");
  vga_puts("  Our friendship lives another day.\n\n");
}

/* =========================================================  COWSAY
 * ========================================================= */
static void cmd_cowsay(const char *text) {
  if (!text || !*text) {
    text = "Moo!";
  }
  
  int len = vslen(text);
  if (len > 38) len = 38; // Ограничение длины
  
  vga_puts("\n ");
  for (int i = 0; i < len + 2; i++) vga_putc('_');
  vga_puts("\n< ");
  for (int i = 0; i < len && text[i]; i++) vga_putc(text[i]);
  vga_puts(" >\n ");
  for (int i = 0; i < len + 2; i++) vga_putc('-');
  vga_puts("\n");
  vga_puts("        \\   ^__^\n");
  vga_puts("         \\  (oo)\\_______\n");
  vga_puts("            (__)\\       )\\/\\\n");
  vga_puts("                ||----w |\n");
  vga_puts("                ||     ||\n\n");
}

/* =========================================================  SL (ПАРОВОЗ)
 * ========================================================= */
static void cmd_sl(void) {
  vga_puts("\n");
  const char *train[] = {
    "      ====        ________                ___________",
    "  _D _|  |_______/        \\__I_I_____===__|_________|",
    "   |(_)---  |   H\\________/ |   |        =|___ ___|",
    "   /     |  |   H  |  |     |   |         ||_| |_||",
    "  |      |  |   H  |__--------------------| [___] |",
    "  | ________|___H__/__|_____/[][]~\\_______|       |",
    "  |/ |   |-----------I_____I [][] []  D   |=======|__",
    "__/ =| o |=-~~\\  /~~\\  /~~\\  /~~\\ ____Y___________|__|",
    " |/-=|___|=O=====O=====O=====O   |_____/~\\___/",
    "  \\_/      \\__/  \\__/  \\__/  \\__/      \\_/"
  };
  
  // Анимация движения слева направо
  for (int offset = -40; offset < 80; offset++) {
    vga_clear(VGA_COLOR_LIGHT_GREEN);
    draw_header();
    ty = 5;
    
    for (int i = 0; i < 10; i++) {
      vga_puts("\n");
      // Печатаем строку с отступом
      for (int s = 0; s < offset && s < VGA_COLS; s++) vga_putc(' ');
      
      int start = (offset < 0) ? -offset : 0;
      const char *line = train[i];
      for (int j = start; line[j] && (offset + j) < VGA_COLS; j++) {
        vga_putc(line[j]);
      }
    }
    vga_update_cursor();
    delay_ms(50);
  }
  
  vga_clear(VGA_COLOR_LIGHT_GREEN);
  draw_header();
  ty = 1;
  vga_puts("\n  [Train has left the station]\n\n");
}

/* =========================================================  FORTUNE COOKIES
 * ========================================================= */
static const char *fortunes[] = {
  "In the land of the blind, the one-eyed is king.",
  "A bug in the code is worth two in the documentation.",
  "Real programmers count from 0.",
  "There are only 10 types of people: those who understand binary and those who don't.",
  "To err is human, to really foul things up requires a computer.",
  "Debugging is twice as hard as writing code in the first place.",
  "Any fool can write code that a computer can understand. Good programmers write code that humans can understand.",
  "First, solve the problem. Then, write the code.",
  "Code never lies, comments sometimes do.",
  "Premature optimization is the root of all evil.",
  "The best way to predict the future is to implement it.",
  "Walking on water and developing software from a specification are easy if both are frozen.",
  "It works on my machine.",
  "A good programmer is someone who always looks both ways before crossing a one-way street.",
  "Programming is like sex: one mistake and you have to support it for the rest of your life.",
  "Always code as if the person who ends up maintaining your code is a violent psychopath who knows where you live.",
  "The computer was born to solve problems that did not exist before.",
  "Software is like entropy: It is difficult to grasp, weighs nothing, and obeys the Second Law of Thermodynamics.",
  "The trouble with programmers is that you can never tell what a programmer is doing until it's too late.",
  "Weeks of coding can save you hours of planning.",
  "If debugging is the process of removing bugs, then programming must be the process of putting them in.",
  "The best thing about a boolean is even if you are wrong, you are only off by a bit.",
  "Without requirements or design, programming is the art of adding bugs to an empty text file.",
  "Before software can be reusable it first has to be usable.",
  "The most disastrous thing that you can ever learn is your first programming language.",
  "A programmer is a person who passes as an exacting expert on the basis of being able to turn out infinite strings of incomprehensible code.",
  "Measuring programming progress by lines of code is like measuring aircraft building progress by weight.",
  "The best performance improvement is the transition from the nonworking state to the working state.",
  "Deleted code is debugged code.",
  "One man's crappy software is another man's full-time job."
};

#define FORTUNE_COUNT (sizeof(fortunes) / sizeof(fortunes[0]))

static void cmd_fortune(void) {
  uint32_t idx = rand_range(0, FORTUNE_COUNT - 1);
  vga_puts("\n  ");
  vga_puts(fortunes[idx]);
  vga_puts("\n\n");
}

/* =========================================================  SHELL (КОМАНДНАЯ
 * ОБОЛОЧКА)
 * ========================================================= */
static char line[80];
static int llen = 0;
static bool fat_ok = false;

static void shell_exec(void) {
  char cmd[32];
  int ci = 0;
  while (line[ci] == ' ' && ci < llen)
    ci++;
  int s = ci;
  while (line[ci] && line[ci] != ' ' && ci < llen)
    ci++;
  int clen = ci - s;
  for (int i = 0; i < clen && i < 31; i++)
    cmd[i] = line[s + i];
  cmd[clen] = 0;
  while (line[ci] == ' ' && ci < llen)
    ci++;
  char *arg = &line[ci];

  if (seq(cmd, "help")) {
    vga_puts("\n Available commands:\n");
    vga_puts("  help           | clear          | ls\n");
    vga_puts("  cat <file>     | edit [file]    | rm <file>\n");
    vga_puts("  touch <file>   | mkdir <dir>    | rmdir <dir>\n");
    vga_puts("  cp <A> <B>     | mv <A> <B>     | color <1-4>\n");
    vga_puts("  echo <text>    | calc N+M       | pwd\n");
    vga_puts("  hexdump [addr] | date           | uptime\n");
    vga_puts("  beep           | mem            | reboot\n");
    vga_puts("  fortune        | cowsay <text>  | sl\n\n");
  } else if (seq(cmd, "clear")) {
    vga_clear(VGA_COLOR_LIGHT_GREEN);
    draw_header();
    ty = 1;
  } else if (seq(cmd, "ls")) {
    vga_puts("\n");
    if (fat_ok)
      fat12_ls();
    else
      vga_puts("  FAT12 not available.\n");
    vga_puts("\n");
  } else if (seq(cmd, "cat")) {
    if (!fat_ok) {
      vga_puts("  FAT12 not available.\n");
      return;
    }
    fat12_cat(arg);
  } else if (seq(cmd, "touch")) {
    if (!fat_ok) {
      vga_puts("  FAT12 not available.\n");
      return;
    }
    if (*arg) {
      if (fat12_write_file(arg, (const uint8_t *)"", 0)) {
        // success; quietly return like posix
      } else
        vga_puts("  Failed to create file.\n");
    } else
      vga_puts("  Usage: touch <filename>\n");
  } else if (seq(cmd, "mkdir")) {
    if (!fat_ok) {
      vga_puts("  FAT12 not available.\n");
      return;
    }
    if (*arg) {
      if (fat_mkdir(arg)) {
      } // quiet
      else
        vga_puts("  Failed to create directory.\n");
    } else
      vga_puts("  Usage: mkdir <dirname>\n");
  } else if (seq(cmd, "rmdir")) {
    if (!fat_ok) {
      vga_puts("  FAT12 not available.\n");
      return;
    }
    if (*arg) {
      if (fat_rmdir(arg)) {
      } // quiet
      else
        vga_puts("  Failed to delete (not found or not empty).\n");
    } else
      vga_puts("  Usage: rmdir <dirname>\n");
  } else if (seq(cmd, "rm")) {
    if (!fat_ok) {
      vga_puts("  FAT12 not available.\n");
      return;
    }
    if (*arg) {
      if (fat_rm(arg)) {
      } // quiet
      else
        vga_puts("  File not found.\n");
    } else
      vga_puts("  Usage: rm <filename>\n");
  } else if (seq(cmd, "cp")) {
    if (!fat_ok) {
      vga_puts("  FAT12 not available.\n");
      return;
    }
    char f1[32], f2[32];
    int i = 0, j = 0;
    while (arg[i] && arg[i] != ' ' && i < 31)
      f1[i] = arg[i], i++;
    f1[i] = 0;
    while (arg[i] == ' ')
      i++;
    while (arg[i] && arg[i] != ' ' && j < 31)
      f2[j] = arg[i], i++, j++;
    f2[j] = 0;
    if (f1[0] && f2[0]) {
      uint8_t buf[8192];
      uint32_t sz;
      if (fat12_read_file(f1, buf, sizeof(buf), &sz)) {
        if (fat12_write_file(f2, buf, sz)) {
        } else
          vga_puts("  Write error.\n");
      } else
        vga_puts("  Source file not found.\n");
    } else
      vga_puts("  Usage: cp <source> <dest>\n");
  } else if (seq(cmd, "mv")) {
    if (!fat_ok) {
      vga_puts("  FAT12 not available.\n");
      return;
    }
    char f1[32], f2[32];
    int i = 0, j = 0;
    while (arg[i] && arg[i] != ' ' && i < 31)
      f1[i] = arg[i], i++;
    f1[i] = 0;
    while (arg[i] == ' ')
      i++;
    while (arg[i] && arg[i] != ' ' && j < 31)
      f2[j] = arg[i], i++, j++;
    f2[j] = 0;
    if (f1[0] && f2[0]) {
      char n8[8], e3[3];
      format_fname(f1, n8, e3);
      char nn8[8], ne3[3];
      format_fname(f2, nn8, ne3);
      if (load_dir(current_dir_cl)) {
        DirEntry *de = (DirEntry *)cur_dir_buf;
        bool found = false;
        for (int k = 0; k < cur_dir_ents; k++, de++) {
          if (!de->name[0])
            break;
          if ((uint8_t)de->name[0] == 0xE5)
            continue;
          bool m = true;
          for (int x = 0; x < 8; x++)
            if (de->name[x] != n8[x])
              m = false;
          for (int x = 0; x < 3; x++)
            if (de->ext[x] != e3[x])
              m = false;
          if (m) {
            for (int x = 0; x < 8; x++)
              de->name[x] = nn8[x];
            for (int x = 0; x < 3; x++)
              de->ext[x] = ne3[x];
            save_dir(current_dir_cl);
            found = true;
            break;
          }
        }
        if (!found)
          vga_puts("  Source file not found.\n");
      }
    } else
      vga_puts("  Usage: mv <old_name> <new_name>\n");
  } else if (seq(cmd, "edit")) {
    if (!fat_ok) {
      vga_puts("  FAT12 not available.\n");
      return;
    }
    cmd_edit(arg);
  } else if (seq(cmd, "color")) {
    uint8_t cols[] = {VGA_COLOR_LIGHT_GREEN, VGA_COLOR_LIGHT_CYAN, 
                      VGA_COLOR_YELLOW, VGA_COLOR_WHITE};
    int n = (*arg >= '1' && *arg <= '4') ? *arg - '1' : -1;
    if (n < 0) {
      vga_puts("  use: color 1-4\n");
      return;
    }
    vga_clear(cols[n]);
    draw_header();
    ty = 1;
    vga_puts("  Theme updated.\n");
  } else if (seq(cmd, "echo")) {
    vga_puts(arg);
    vga_putc('\n');
  } else if (starts(line, "calc ") || seq(cmd, "calc")) {
    cmd_calc(*arg ? arg : line + 5);
  } else if (seq(cmd, "hexdump")) {
    cmd_hexdump(arg);
  } else if (seq(cmd, "date") || seq(cmd, "uptime")) {
    vga_putc('\n');
    print_datetime();
    vga_putc('\n');
  } else if (seq(cmd, "beep")) {
    beep(880, 300);
    vga_puts("  *BEEP* (880 Hz, 300ms)\n");
  } else if (seq(cmd, "mem")) {
    vga_puts("\n  0x00000-0x007FF: BIOS\n  0x09000-0x0FFFF: Stage 2\n");
    vga_puts("  0x10000-0x9EFFF: Kernel\n  0xA0000-0xBFFFF: Video Memory\n\n");
  } else if (starts(line, "hack")) {
    cmd_hack();
  } else if (seq(cmd, "coffee")) {
    cmd_coffee();
  } else if (seq(cmd, "matrix")) {
    cmd_matrix();
  } else if (seq(cmd, "pwd")) {
    vga_puts("  ");
    vga_puts(current_path);
    vga_puts("\n");
  } else if (seq(cmd, "cd")) {
    if (*arg) {
      if (!fat12_cd(arg))
        vga_puts("  Directory not found.\n");
    } else {
      vga_puts("  ");
      vga_puts(current_path);
      vga_puts("\n");
    }
  } else if (seq(cmd, "uname")) {
    vga_puts("  D4rkOS Kernel 1.0 (i386)\n");
  } else if (seq(cmd, "whoami")) {
    vga_puts("  root\n");
  } else if (starts(line, "sudo")) {
    cmd_sudo();
  } else if (seq(cmd, "fortune")) {
    cmd_fortune();
  } else if (seq(cmd, "cowsay")) {
    cmd_cowsay(arg);
  } else if (seq(cmd, "sl")) {
    cmd_sl();
  } else if (seq(cmd, "reboot")) {
    uint8_t tmp = 0;
    __asm__ volatile("lidt %0\nint $0x03" ::"m"(tmp));
  } else if (clen > 0) {
    vga_puts("  Unknown command. Type 'help'.\n");
  }
}

/* =========================================================  ТОЧКА ВХОДА (MAIN)
 * ========================================================= */
void kernel_main(void) {
  idt_init();
  outb(0x43, 0x36);
  uint16_t divisor = 1193180 / 1000;
  outb(0x40, divisor & 0xFF);
  outb(0x40, divisor >> 8);

  vga_clear(VGA_COLOR_LIGHT_GREEN);
  draw_header();
  ty = 1;

  vga_puts("  D4rkOS v1.0 | 32-bit Protected Mode | Intel i386\n");
  vga_puts("  VGA Text 80x25 | ATA PIO | FAT12 Filesystem\n\n");

  /* Инициализируем генератор случайных чисел */
  srand(timer_ticks);

  fat_ok = fat12_init();
  if (fat_ok)
    vga_puts("  FAT12 Filesystem:  OK    (LBA 300+)\n\n");
  else
    vga_puts("  FAT12 Filesystem:  NOT FOUND\n\n");

  for (;;) {
    vga_setc(VGA_COLOR_LIGHT_CYAN);
    vga_puts("D4rkOS:");
    vga_puts(current_path);
    vga_puts("# ");
    vga_setc(VGA_COLOR_LIGHT_GREEN);
    llen = 0;
    for (;;) {
      char c = kb_getchar();
      if (c == '\n') {
        vga_putc('\n');
        vga_update_cursor();
        line[llen] = 0;
        break;
      }
      if (c == '\b') {
        if (llen > 0) {
          llen--;
          vga_putc('\b');
          vga_update_cursor();
        }
        continue;
      } /* Обработка Backspace в шелле */
      if (llen < 79) {
        line[llen++] = c;
        vga_putc(c);
        vga_update_cursor();
      }
    }
    shell_exec();
  }
}
