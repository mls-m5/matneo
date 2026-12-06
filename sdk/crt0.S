/* Entry point of a Neo SmartApplet built with stock gcc -msep-data.
 * The OS calls  void entry(uint32_t message, uint32_t param, uint32_t *status)
 * with A5 = the applet's RAM. MSG_INIT (0x18) sets up that RAM, then every
 * message goes to ProcessMessage(message, param, status). See
 * docs/applet-sdk.md and sdk/neo-applet.ld.
 */
    .section .text._neo_entry,"ax"
    .balign 2
    .globl _neo_entry
    .type _neo_entry,@function
_neo_entry:
    cmpi.l  #0x18, 4(%sp)
    bne.s   .Ldispatch
    movem.l %d2/%a2-%a3, -(%sp)

    lea     _neo_entry(%pc), %a2
    suba.l  #_neo_entry, %a2            /* a2 = the applet's flash address */

    /* Copy the RAM image (GOT and data) to A5. */
    move.l  %a2, %a0
    adda.l  #_neo_image_offset, %a0
    move.l  %a5, %a1
    move.l  #_neo_image_size, %d0
    bra.s   2f
1:  move.b  (%a0)+, (%a1)+
2:  subq.l  #1, %d0
    bcc.s   1b

    /* Clear bss. */
    move.l  %a5, %a1
    adda.l  #_neo_bss_offset, %a1
    move.l  #_neo_bss_size, %d0
    bra.s   4f
3:  clr.b   (%a1)+
4:  subq.l  #1, %d0
    bcc.s   3b

    /* Rebase every GOT entry. */
    move.l  %a5, %a1
    move.l  #_neo_got_size, %d2
    lsr.l   #2, %d2
    bra.s   6f
5:  move.l  (%a1), %d0
    bsr.s   .Lrebase
    move.l  %d0, (%a1)+
6:  subq.l  #1, %d2
    bcc.s   5b

    /* Rebase the pointers listed in the fixup table (A5-relative offsets). */
    move.l  %a2, %a3
    adda.l  #_neo_fixups_offset, %a3
    move.l  (%a3)+, %d2
    bra.s   8f
7:  move.l  %a5, %a1
    adda.l  (%a3)+, %a1
    move.l  (%a1), %d0
    bsr.s   .Lrebase
    move.l  %d0, (%a1)
8:  subq.l  #1, %d2
    bcc.s   7b

    movem.l (%sp)+, %d2/%a2-%a3
.Ldispatch:
    lea     _neo_entry(%pc), %a0
    suba.l  #_neo_entry, %a0
    adda.l  #ProcessMessage, %a0
    jmp     (%a0)

/* d0: a link-time address -> run-time address (a2 = flash base, a5 = RAM). */
.Lrebase:
    tst.l   %d0
    bmi.s   9f
    add.l   %a2, %d0
    rts
9:  bclr    #31, %d0
    add.l   %a5, %d0
    rts
    .size _neo_entry, .-_neo_entry

    .section .note.GNU-stack,"",@progbits
