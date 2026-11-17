! exitgo.s - start GinBoot (a Ginsu 1ST_READ.BIN) from PotatoDC.
!
! The hand-over of the Manifest exit loader (Manifest\disc\hacking\EXIT_LOADER,
! confirmed on a console on 2026-11-11), unchanged except for its inputs:
!
!   r4 = GinBoot image, P2 (uncached) address, already un-inverted, in RAM
!   r5 = its length in 32-bit words
!
! PotatoDC itself runs at 0x8c010000, where GinBoot goes, so this code must
! NOT run in place: exit.c copies _exitgo_start.._exitgo_end to a buffer and
! calls that copy through P2. Everything here is position-independent (bsr,
! PC-relative literals) and uses no stack. It never returns.
!
!   1. quiesce the hardware (Maple, pending DMAs, Holly interrupts, G2 DMA,
!      TA DMA, PVR, AICA, TMU, IPR),
!   2. write back + invalidate the operand cache,
!   3. copy GinBoot to 0x8c010000 through P2, straight to RAM,
!   4. paint the screen black,
!   5. hand over with GINXFER.BIN's register state.

        .text
        .balign 32
        .globl  _exitgo_start
        .globl  _exitgo_end

_exitgo_start:
exitgo: mov     r4,r10                  ! keep the inputs in registers the
        mov     r5,r11                  ! quiesce code does not use
        mov.l   L_srnorm,r0
        ldc     r0,sr                   ! MD=1 RB=0 BL=0 FD=0 imask=15
        mov     #0,r3
        mov.l   L_maple,r1              ! Maple: no auto trigger, wait idle, off
        mov.l   r3,@r1                  ! MDTSEL
        bsr     waitclr
        add     #8,r1                   ! MDST
        add     #-4,r1
        mov.l   r3,@r1                  ! MDEN
        mov.l   L_gdst,r1               ! a GD-ROM or TA DMA still in flight
        bsr     waitclr                 ! would keep writing to RAM: let it
        nop                             ! finish (registers are only read)
        mov.l   L_c2dst,r1
        bsr     waitclr
        nop
        mov.l   L_iml,r1                ! Holly: mask everything, clear pending
        mov.l   r3,@r1
        mov.l   r3,@(4,r1)
        mov.l   r3,@(8,r1)
        mov.l   r3,@(16,r1)
        mov.l   r3,@(20,r1)
        mov.l   r3,@(24,r1)
        mov.l   r3,@(32,r1)
        mov.l   r3,@(36,r1)
        mov.l   r3,@(40,r1)
        mov.l   L_ist,r1
        mov.l   L_clrnrm,r0
        mov.l   r0,@r1
        mov     #-1,r0
        mov.l   r0,@(8,r1)
        mov.l   L_g2a,r1                ! G2 DMA off
        mov.l   r3,@r1
        mov.l   r3,@(32,r1)
        mov.l   L_g2b,r1
        mov.l   r3,@r1
        mov.l   r3,@(32,r1)
        mov.l   L_chcr2,r1              ! DMAC ch2 (TA) off
        mov.l   @r1,r0
        mov     #-2,r2
        and     r2,r0
        mov.l   r0,@r1
        mov.l   L_pvrrst,r1             ! PVR: soft reset (TA + core), release
        mov     #-1,r0
        mov.l   r0,@r1
        mov.l   r3,@r1
        mov.l   L_armrst,r4             ! AICA: ARM7 reset + key-off all
        bsr     g2wait
        nop
        mov.l   @r4,r0
        or      #1,r0
        mov.l   r0,@r4
        mov.l   L_aica,r4
        mov     #64,r5
        mov.l   L_kmask,r6
        mov.l   L_kexec,r7
        mov.l   L_0080,r8
72:     bsr     g2wait
        nop
        mov.l   @r4,r0
        and     r6,r0
        or      r7,r0
        mov.l   r0,@r4
        add     r8,r4
        dt      r5
        bf      72b

        mov     #0,r0                   ! timers off, no on-chip interrupt left
        mov.l   L_tstr,r1
        mov.b   r0,@r1                  ! TSTR
        mov.l   L_tcr0,r1
        mov.w   r0,@r1                  ! TCR0 (UNF/UNIE)
        mov.w   r0,@(12,r1)             ! TCR1
        mov.w   r0,@(24,r1)             ! TCR2
        mov.l   L_ipra,r1
        mov.w   r0,@r1                  ! IPRA
        mov.w   r0,@(4,r1)              ! IPRB
        mov.w   r0,@(8,r1)              ! IPRC

        mov.l   L_ocaa,r1               ! operand cache: every entry is written
        mov.l   L_512,r2                ! back (if dirty) and invalidated
73:     mov.l   r3,@r1
        dt      r2
        bf/s    73b
        add     #32,r1

        mov     r10,r1                  ! copy GinBoot to 0x8c010000, P2 to P2
        mov.l   L_dest,r2
        mov     r11,r4
75:     mov.l   @r1+,r0
        mov.l   r0,@r2
        dt      r4
        bf/s    75b
        add     #4,r2

        bsr     paint                   ! black screen
        mov     #0,r0

        mov.l   L_ccr,r1                ! instruction cache invalidate
        mov.l   @r1,r0
        mov.l   L_ici,r2
        or      r2,r0
        mov.l   r0,@r1
        nop
        nop
        nop
        nop
        nop
        nop
        nop
        nop

        mov.l   L_fpscr,r0              ! hand over
        lds     r0,fpscr
        stc     sr,r0
        mov.l   L_srmask,r1
        and     r1,r0
        ldc     r0,sr
        mov     #0,r0
        lds     r0,mach
        mov     #0x28,r0
        lds     r0,macl
        mov     #0,r0
        lds     r0,pr
        mov.l   L_stack,r0
        ldc     r0,vbr
        mov.l   L_gbr,r0
        ldc     r0,gbr
        mov.l   L_entry,r0
        ldc     r0,spc
        mov.l   L_ssr,r0
        ldc     r0,ssr
        mov.l   L_r0,r0
        mov.l   L_800,r1
        mov     r1,r2
        mov     #0,r3
        mov     #0,r4
        mov     #0,r5
        mov     #0,r6
        mov     #0,r7
        mov     #0,r8
        mov     #0,r9
        mov     #0,r10
        mov     #0,r11
        mov     #0,r12
        mov     #0,r13
        mov     #0,r14
        mov.l   L_stack,r15
        rte
        nop

! paint: fill the displayed frame buffer with r0 (two RGB565 pixels);
!        clobbers r1, r2
paint:  mov.l   L_fbsof,r1
        mov.l   @r1,r1
        mov.l   L_fbmask,r2
        and     r2,r1
        mov.l   L_vram,r2
        or      r2,r1
        mov.l   L_fbwords,r2
76:     mov.l   r0,@r1
        dt      r2
        bf/s    76b
        add     #4,r1
        rts
        nop

! waitclr: wait until bit 0 of @r1 is clear (timeout); clobbers r0, r2
waitclr:
        mov.l   L_tmo,r2
70:     mov.l   @r1,r0
        tst     #1,r0
        bt      71f
        dt      r2
        bf      70b
71:     rts
        nop

! g2wait: wait for the G2 FIFO (timeout); clobbers r0, r2, r9
g2wait: mov.l   L_g2fifo,r2
        mov.l   L_tmo,r9
78:     mov.l   @r2,r0
        tst     #0x11,r0
        bt      79f
        dt      r9
        bf      78b
79:     rts
        nop

        .balign 4
L_srnorm: .long 0x400000f0
L_maple:  .long 0xa05f6c10
L_gdst:   .long 0xa05f7418
L_c2dst:  .long 0xa05f6808
L_tmo:    .long 0x00100000
L_iml:    .long 0xa05f6910
L_ist:    .long 0xa05f6900
L_clrnrm: .long 0x003fffff
L_g2a:    .long 0xa05f7814
L_g2b:    .long 0xa05f7854
L_chcr2:  .long 0xffa0002c
L_pvrrst: .long 0xa05f8008
L_armrst: .long 0xa0702c00
L_aica:   .long 0xa0700000
L_kmask:  .long 0xffffbfff
L_kexec:  .long 0x00008000
L_0080:   .long 0x00000080
L_g2fifo: .long 0xa05f688c
L_tstr:   .long 0xffd80004
L_tcr0:   .long 0xffd80010
L_ipra:   .long 0xffd00004
L_ocaa:   .long 0xf4000000
L_512:    .long 512
L_dest:   .long 0xac010000
L_ccr:    .long 0xff00001c
L_ici:    .long 0x00000800
L_fpscr:  .long 0x00040001
L_srmask: .long 0xdfffffff
L_stack:  .long 0x8c00f400
L_gbr:    .long 0x8c000000
L_entry:  .long 0xac010000
L_ssr:    .long 0x700000f0
L_r0:     .long 0x8c0100a0
L_800:    .long 0x00000800
L_fbsof:  .long 0xa05f8050
L_fbmask: .long 0x007ffffc
L_vram:   .long 0xa5000000
L_fbwords:.long 0x00025800
_exitgo_end:
