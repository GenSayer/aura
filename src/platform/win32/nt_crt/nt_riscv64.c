/* The helper Clang calls on Windows on 64-bit RISC-V (the LiberNT build,
 * docs/win32.md "To build for RISC-V"). The processor has instructions for
 * the rest.
 *
 * __chkstk touches each page of a new frame, from the top down, so that
 * the guard page grows the stack in order. In: t1, the frame's size in
 * bytes, and t0, where to return. The caller moves sp itself, by t1, so
 * t1 and every other register come back as they were: the two used here
 * are kept below sp meanwhile. */
__attribute__((naked)) void __chkstk(void)
{
    __asm__ volatile("sd t5, -8(sp)\n\t"
                     "sd t6, -16(sp)\n\t"
                     "sub t6, sp, t1\n\t" /* the new sp */
                     "mv t5, sp\n"
                     "1:\n\t"
                     "lui t1, 1\n\t"
                     "sub t5, t5, t1\n\t"
                     "bltu t5, t6, 2f\n\t"
                     "lb zero, 0(t5)\n\t"
                     "j 1b\n"
                     "2:\n\t"
                     "lb zero, 0(t6)\n\t"
                     "sub t1, sp, t6\n\t"
                     "ld t5, -8(sp)\n\t"
                     "ld t6, -16(sp)\n\t"
                     "jr t0\n");
}
