// Las bibliotecas ya compiladas del SDK (libpng, FreeType, pthread) reservan un jmp_buf mas
// pequeno que el que escribe la libc actual, y esos bytes de mas pisan memoria vecina en la
// consola. Esta version guarda solo los registros enteros y cabe en ambos.
// Problema documentado por el proyecto VivoTube (MIT).
__asm__(
    ".syntax unified\n.thumb\n.text\n.align 2\n"
    ".global setjmp\n.thumb_func\n.type setjmp, %function\nsetjmp:\n"
    "  mov ip, sp\n  stmia r0!, {r4-r11, ip, lr}\n  movs r0, #0\n  bx lr\n"
    ".global longjmp\n.thumb_func\n.type longjmp, %function\nlongjmp:\n"
    "  ldmia r0!, {r4-r11, ip, lr}\n  mov sp, ip\n  movs r0, r1\n  it eq\n  moveq r0, #1\n  bx lr\n");
