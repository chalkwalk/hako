/* SPDX-License-Identifier: MIT */
/* Going back to an app as it was, after the launcher's menu (an app defines APP_RESUME before
 * app.h). Three clicks of the power button then keep the app: its place is saved (setjmp), a
 * record says where to come back in (launch.h's launch_resume_note), the caches are written to
 * memory, and the loader starts the launcher as before. The launcher shows "back to NAME" first
 * in its menu; picked, it jumps to resume_entry below. There the app's data pointer and a stack
 * of its own are set (the app's stack is where it was left, in use), interrupts are off until
 * app.h's app_back has armed the app's own again, and longjmp returns into reload_poll as if the
 * menu had never been (launch_to_loader wrote the caches back first): app_back sets up the
 * hardware again (the panel, keys, USB, the disk the computer may have written) and calls
 * resume_hook, the app's own part (its audio, a full redraw).
 *
 * What makes it possible: an app's memory is one block below the launcher (sdk/gcc/app.ld),
 * and the loader and the launcher leave it alone while only the menu shows
 * (measured 2026-11-15); the launcher clears the record before it loads anything there.
 * Not resumable: a dual-role app while it is the USB host (it goes to the menu the old way). */

#include <setjmp.h>

static jmp_buf resume_ctx;
static void (*resume_back_hook)(void);      /* app.h: the hardware again */
static void (*resume_hook)(void);           /* the app: its audio, its screen */
static unsigned resume_count;               /* times come back */
uint64_t app_resume_stack[512] NOINIT;      /* 4 KB for resume_c (globals: the asm names them) */
void resume_c(void);

#define RESUME_DP   "__c6xabi_DSBT_BASE"
#define RESUME_ASM  __asm__

/* The launcher jumps here with its own stack, data pointer and interrupts: none of them the
 * app's. A fresh stack (the app's own holds the frames it left), the app's B14, AMR linear. */
RESUME_ASM("\t.text\n"
        "\t.global resume_entry\n"
        "\t.global " RESUME_DP "\n"
        "resume_entry:\n"
        "\tmvkl .s2 app_resume_stack + 4096 - 8, b15\n"
        "\tmvkh .s2 app_resume_stack + 4096 - 8, b15\n"
        "\tmvkl .s2 " RESUME_DP ", b14\n"
        "\tmvkh .s2 " RESUME_DP ", b14\n"
        "\tmvk .s2 0, b0\n"
        "\tmvc .s2 b0, amr\n"
        "\tmvkl .s2 resume_c, b0\n"
        "\tmvkh .s2 resume_c, b0\n"
        "\tb .s2 b0\n"
        "\tnop 5\n");
void resume_entry(void);

void resume_c(void)
{
    CREG_SET(CSR, CSR & ~1u);               /* the launcher's interrupts off: its vectors aren't ours */
    CREG_SET(IER, 0);
    launch_resume_clear();                  /* once: a hang from here on is not resumed into */
    resume_count++;
    longjmp(resume_ctx, 1);
}
