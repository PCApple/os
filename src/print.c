#include "include/print.h"
#include "include/strings.h"
#include "include/terminal.h"
#include <stdarg.h>

void printk(const char* format, ...){
  va_list ap;
  va_start(ap, format);
  char num_buf[64];
  for (size_t i = 0; format && format[i]; i++){
    if (format[i] != '%'){
      if (format[i] == '\n'){
        terminal_writestring("\n");
        continue;
      }
      terminal_putchar(format[i]);
      continue;
    }
    i++;
    char c = format[i];
    if (!c) break;
    if (c == '%'){
      terminal_putchar('%');
    } else if (c == 'c'){
      char ch = (char)va_arg(ap, int);
      terminal_putchar(ch);
    } else if (c == 's') {
      const char* s = va_arg(ap, const char*);
      terminal_writestring(s);
    } else if (c == 'd' || c == 'i') {
      int v = va_arg(ap, int);
      itoa(num_buf, 'd', v);
      terminal_writestring(num_buf);
    } else if (c == 'u') {
      uint32_t v = va_arg(ap, uint32_t);
      itoa(num_buf,'u',v);
      terminal_writestring(num_buf);
    } else if (c == 'x') {
      uint32_t v = va_arg(ap,uint32_t);
      itoa(num_buf,'x',v);
      terminal_writestring(num_buf);
    } else {
      terminal_putchar('%');
      terminal_putchar(c);
    }
  }
  va_end(ap);
}
