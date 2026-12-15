/* The helper Clang calls on IA-64 that only Microsoft's compiler supplies
 * (the IA-64 build, docs/win32.md "To build for Itanium").
 *
 * __chkstk, the stack probe: called with brl.call b7 before a function
 * takes a frame larger than a page, with the frame's size in r26. It
 * touches the stack a page at a time below r12, so that Windows commits
 * each page through its guard page in turn, and changes nothing but the
 * scratch registers r26, r27, r28 and p6 (the counted loop's ar.lc is put
 * back). Pages are 8 KB on IA-64; probing every 4 KB is safe as well. */
__asm__(
    "\t.text\n"
    "\t.global .__chkstk\n"
    "\t.proc .__chkstk\n"
    ".__chkstk:\n"
    "\tmov r27 = ar.lc\n"
    "\tshr.u r26 = r26, 12\n"
    "\tmov r28 = r12 ;;\n"
    "\tcmp.eq p6, p0 = 0, r26\n"
    "\tadds r26 = -1, r26 ;;\n"
    "\tmov ar.lc = r26\n"
    "(p6)\tbr.ret.sptk.few b7 ;;\n"
    ".Lau_probe:\n"
    "\tadds r28 = -4096, r28 ;;\n"
    "\tld8 r26 = [r28]\n"
    "\tbr.cloop.sptk.few .Lau_probe ;;\n"
    "\tmov ar.lc = r27\n"
    "\tbr.ret.sptk.few b7\n"
    "\t.endp .__chkstk\n");
