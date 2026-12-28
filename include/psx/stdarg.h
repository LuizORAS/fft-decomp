#ifndef PSX_STDARG_H
#define PSX_STDARG_H

#ifdef PORT
/* The port's compiler finds the arguments, which x86-64 passes in registers. */
typedef __builtin_va_list va_list;

#    define va_start(ap, last) __builtin_va_start(ap, last)
#    define va_arg(ap, type)   __builtin_va_arg(ap, type)
#    define va_end(ap)         __builtin_va_end(ap)
#else
/* Psy-Q GCC arguments occupy whole 32-bit int slots. */
typedef char* va_list;

#    define __va_rounded_size(type) (((sizeof(type) + sizeof(int) - 1) / sizeof(int)) * sizeof(int))
#    define va_start(ap, last)      (ap = (char*)&(last) + __va_rounded_size(last))
#    define va_arg(ap, type)        (ap += __va_rounded_size(type), *(type*)(ap - __va_rounded_size(type)))
#    define va_end(ap)              (ap = (char*)0)
#endif

#endif
