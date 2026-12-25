#include "include/terminal.h"
#include "include/keyboard_driver.h"

#include "include/io.h"
#include "include/utils.h"

enum { VGA_CRTC_INDEX = 0x3D4, VGA_CRTC_DATA = 0x3D5 };

size_t terminal_row;
size_t terminal_column;
uint8_t terminal_color;
uint16_t* terminal_buffer;
uint8_t make_color(enum vga_color fg, enum vga_color bg)
{
  return fg | bg << 4;
}
 
uint16_t make_vgaentry(char c, uint8_t color)
{
  uint16_t c16 = c;
  uint16_t color16 = color;
  return c16 | color16 << 8;
}
 
static void terminal_update_cursor(void)
{
  // Keep the indexed VGA register writes together across interrupts.
  uint32_t flags = irq_save();
  uint16_t pos = terminal_row * VGA_WIDTH + terminal_column;
  outb(0x0E, VGA_CRTC_INDEX);
  outb(pos >> 8, VGA_CRTC_DATA);
  outb(0x0F, VGA_CRTC_INDEX);
  outb(pos & 0xFF, VGA_CRTC_DATA);
  irq_restore(flags);
}

void terminal_initialize(void)
{
  terminal_color = make_color(COLOR_LIGHT_GREY, COLOR_BLACK);
  terminal_buffer = (uint16_t*) 0xB8000;

  // Enable the hardware cursor without changing its scanline shape.
  outb(0x0A, VGA_CRTC_INDEX);
  outb(inb(VGA_CRTC_DATA) & ~0x20, VGA_CRTC_DATA);
  terminal_clear();
}

void terminal_setcolor(uint8_t color)
{
  terminal_color = color;
}
 
void terminal_putentryat(char c, uint8_t color, size_t x, size_t y)
{
  const size_t index = y * VGA_WIDTH + x;
  terminal_buffer[index] = make_vgaentry(c, color);
}
 
static void terminal_next_row(void)
{
  terminal_column = 0;
  if (++terminal_row < VGA_HEIGHT)
    return;

  size_t last_row = (VGA_HEIGHT - 1) * VGA_WIDTH;
  for (size_t i = 0; i < last_row; ++i)
    terminal_buffer[i] = terminal_buffer[i + VGA_WIDTH];
  for (size_t x = 0; x < VGA_WIDTH; ++x)
    terminal_buffer[last_row + x] = make_vgaentry(' ', terminal_color);
  terminal_row = VGA_HEIGHT - 1;
}

static void terminal_write_char(char c)
{
  if (c == '\n') {
    terminal_next_row();
    return;
  }
  if (c == '\b') {
    if (terminal_column > 0) {
      terminal_column--;
      terminal_putentryat(' ', terminal_color, terminal_column, terminal_row);
    } else {
      if (terminal_row > 0) {
        terminal_row--;
        terminal_column = VGA_WIDTH - 1;
        terminal_putentryat(' ', terminal_color, terminal_column, terminal_row);
      } else {
        terminal_putentryat(' ', terminal_color, terminal_column, terminal_row);
      }
    }
    return;
  }
  terminal_putentryat(c, terminal_color, terminal_column, terminal_row);
  if (++terminal_column == VGA_WIDTH)
    terminal_next_row();
}


void terminal_putchar(char c)
{
  terminal_write_char(c);
  terminal_update_cursor();
}

void terminal_writestring(const char* data)
{
  while (*data)
    terminal_write_char(*data++);
  terminal_update_cursor();
}

void terminal_write_hex(uint32_t value)
{
  char buffer[9]; // 8 hex digits + null terminator
  buffer[8] = '\0';
  for (int i = 7; i >= 0; --i) {
    uint8_t digit = value & 0xF;
    if (digit < 10) {
      buffer[i] = '0' + digit;
    } else {
      buffer[i] = 'A' + (digit - 10);
    }
    value >>= 4;
  }
  terminal_writestring(buffer);
}

void terminal_clear()
{
  for (size_t y = 0; y < VGA_HEIGHT; y++)
  {
    for (size_t x = 0; x < VGA_WIDTH; x++)
    {
      terminal_putentryat(' ', terminal_color, x, y);
    }
  }
  terminal_row = 0;
  terminal_column = 0;
  terminal_update_cursor();
}

size_t terminal_readline(char*buffer, size_t max_length){
  if (buffer == NULL || max_length == 0) {
      return 0;
  }
  size_t i = 0;
  while(1){
      char c;
      if(keyboard_read_key(&c) == 0){
          if(c == '\n'){
              buffer[i] = '\0';
              terminal_putchar('\n');
              return i;
          } else if(c == '\b'){
              if(i > 0){
                  i--;
                  terminal_putchar('\b');
              }
          } else if (i < max_length - 1){
              buffer[i++] = c;
              terminal_putchar(c);
          }
      }
  }
  buffer[i] = '\0';
  return i;
}
