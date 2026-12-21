/* hib_save_context and hib_load_context (hibctx.h): the callee-saved
 * registers, sp and ra, as a C caller expects them to survive a call. */
#define CTX_RA 0
#define CTX_SP 8
#define CTX_S(n) (16 + (n) * 8)

    .section .text
    .globl hib_save_context
/* long hib_save_context(struct hib_context *c = a0) */
hib_save_context:
    sd      ra, CTX_RA(a0)
    sd      sp, CTX_SP(a0)
    sd      s0, CTX_S(0)(a0)
    sd      s1, CTX_S(1)(a0)
    sd      s2, CTX_S(2)(a0)
    sd      s3, CTX_S(3)(a0)
    sd      s4, CTX_S(4)(a0)
    sd      s5, CTX_S(5)(a0)
    sd      s6, CTX_S(6)(a0)
    sd      s7, CTX_S(7)(a0)
    sd      s8, CTX_S(8)(a0)
    sd      s9, CTX_S(9)(a0)
    sd      s10, CTX_S(10)(a0)
    sd      s11, CTX_S(11)(a0)
    li      a0, 0
    ret

    .globl hib_load_context
/* void hib_load_context(const struct hib_context *c = a0, long value = a1) */
hib_load_context:
    ld      ra, CTX_RA(a0)
    ld      sp, CTX_SP(a0)
    ld      s0, CTX_S(0)(a0)
    ld      s1, CTX_S(1)(a0)
    ld      s2, CTX_S(2)(a0)
    ld      s3, CTX_S(3)(a0)
    ld      s4, CTX_S(4)(a0)
    ld      s5, CTX_S(5)(a0)
    ld      s6, CTX_S(6)(a0)
    ld      s7, CTX_S(7)(a0)
    ld      s8, CTX_S(8)(a0)
    ld      s9, CTX_S(9)(a0)
    ld      s10, CTX_S(10)(a0)
    ld      s11, CTX_S(11)(a0)
    mv      a0, a1
    ret
