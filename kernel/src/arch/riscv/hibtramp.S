/* The restore trampoline and its relay (hibtramp.h). Position-independent:
 * it is copied to a page of its own and run there with translation off. */
#define P_PAIRS 0
#define P_COUNT 8
#define P_CTX 16
#define P_SATP 24
#define P_LANDING 32
#define P_TRAMPOLINE 40
#define P_TARGET 48
#define CTX_RA 0
#define CTX_SP 8
#define CTX_S(n) (16 + (n) * 8)
#define SBI_HSM 0x48534D
#define HSM_START 0
#define HSM_STOP 1
#define HSM_STATUS 2
#define HSM_STOPPED 1

    .section .text
    .balign 4096
    .globl hib_trampoline_start
/* a0 = this hart's id, a1 = the plan (physical) */
hib_trampoline_start:
    mv      tp, a0
    ld      t0, P_PAIRS(a1)
    ld      t1, P_COUNT(a1)
1:  beqz    t1, 3f
    ld      t2, 0(t0)
    ld      t3, 8(t0)
    li      t4, 512
2:  ld      t5, 0(t2)
    sd      t5, 0(t3)
    addi    t2, t2, 8
    addi    t3, t3, 8
    addi    t4, t4, -1
    bnez    t4, 2b
    addi    t0, t0, 16
    addi    t1, t1, -1
    j       1b
3:  fence   rw, rw
    fence.i
    ld      t6, P_CTX(a1)
    ld      ra, CTX_RA(t6)
    ld      sp, CTX_SP(t6)
    ld      s0, CTX_S(0)(t6)
    ld      s1, CTX_S(1)(t6)
    ld      s2, CTX_S(2)(t6)
    ld      s3, CTX_S(3)(t6)
    ld      s4, CTX_S(4)(t6)
    ld      s5, CTX_S(5)(t6)
    ld      s6, CTX_S(6)(t6)
    ld      s7, CTX_S(7)(t6)
    ld      s8, CTX_S(8)(t6)
    ld      s9, CTX_S(9)(t6)
    ld      s10, CTX_S(10)(t6)
    ld      s11, CTX_S(11)(t6)
    ld      t5, P_LANDING(a1)
    csrw    stvec, t5
    ld      t5, P_SATP(a1)
    sfence.vma
    csrw    satp, t5
    sfence.vma
    /* The fetch here is translated, misses, and traps to stvec. */
4:  j       4b

    .globl hib_relay_entry
/* a0 = this (relay) hart's id, a1 = the plan: starts the target once it
 * has stopped, then stops. */
hib_relay_entry:
    mv      s0, a1
5:  li      a7, SBI_HSM
    li      a6, HSM_STATUS
    ld      a0, P_TARGET(s0)
    ecall
    bnez    a0, 5b              /* the call failed: ask again */
    li      t0, HSM_STOPPED
    bne     a1, t0, 5b
    li      a7, SBI_HSM
    li      a6, HSM_START
    ld      a0, P_TARGET(s0)
    ld      a1, P_TRAMPOLINE(s0)
    mv      a2, s0
    ecall
6:  li      a7, SBI_HSM
    li      a6, HSM_STOP
    ecall
    j       6b
    .globl hib_trampoline_end
hib_trampoline_end:

    .balign 4
    .globl hib_resume_landing
/* Where the saved kernel resumes: a second return from hib_save_context. */
hib_resume_landing:
    li      a0, 1
    ret
