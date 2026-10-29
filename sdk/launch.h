/* SPDX-License-Identifier: MIT */
/* The launcher's mailbox: how the launcher (launcher/, run as APP.BIN by the flashed
 * loader) and the apps it starts talk across a restart. It is a few bytes of DDR at a fixed
 * address that nothing else uses (below the apps at 0xC1800000, above the loader) and that
 * nothing clears, so it survives the jump back to the loader but not a power cycle.
 *
 *   the launcher, starting an app:   cmd LAUNCH_NONE, name = the app's file, hdr = its header
 *   an app, going back to the menu:  launch_request(LAUNCH_MENU, 0) then app_reload()
 *   an app whose file changed:       launch_request(LAUNCH_RUN, its name) then app_reload()
 *
 * A checksum guards it: after power-on DDR holds noise, which reads as "no mailbox".
 * launch_to_loader() starts the flashed loader again (its entry read from the SYSTEM
 * image's mmtd header, as the bootloader uses it); include after spiflash.h. With
 * LAUNCH_BOX_ONLY defined, only the mailbox (sdk/gcc/start.c's guard: no flash there). */

#include <stddef.h>

#define LAUNCH_MAILBOX  0xC17FF000u
#define LAUNCH_MAGIC    0x4C5A454Cu         /* "LEZL" */

enum { LAUNCH_NONE, LAUNCH_MENU, LAUNCH_RUN };

struct launch_mailbox {
    uint32_t magic, cmd;
    char name[16];                          /* 8.3, "SYNTH.APP"; the running app or the one to run */
    uint8_t hdr[32];                        /* the running app's APP header (its CRC tells a new file) */
    uint32_t check;
};

#define launch_box      ((volatile struct launch_mailbox *)LAUNCH_MAILBOX)

/* Where the flashed loader starts, for start.c's guard, which can't read the flash. The
 * loader writes it as it starts, and launch_loader_entry() each time it reads the flash
 * (the launcher at start-up, rescue_arm in app_begin), so it holds whichever loader is
 * flashed now; a new loader build moves its entry. Noise after power-on fails the check. */
#define LAUNCH_ENTRY_REC    0xC17FF100u
#define LAUNCH_ENTRY_MAGIC  0x4C445245u     /* "ERDL" */
#define launch_entry_rec    ((volatile uint32_t *)LAUNCH_ENTRY_REC)

static void launch_entry_note(uint32_t e)
{
    launch_entry_rec[0] = LAUNCH_ENTRY_MAGIC;
    launch_entry_rec[1] = e;
    launch_entry_rec[2] = e ^ LAUNCH_ENTRY_MAGIC ^ 0x5A5A5A5Au;
}

/* The loader's entry as last noted, or 0 if none since power-on */
static uint32_t launch_entry_noted(void)
{
    uint32_t e = launch_entry_rec[1];
    return launch_entry_rec[0] == LAUNCH_ENTRY_MAGIC
        && launch_entry_rec[2] == (e ^ LAUNCH_ENTRY_MAGIC ^ 0x5A5A5A5Au) ? e : 0;
}

static uint32_t launch_sum(void)
{
    const volatile uint32_t *w = (const volatile uint32_t *)LAUNCH_MAILBOX;
    uint32_t s = 0x9E3779B9u;
    unsigned i;
    for (i = 0; i < offsetof(struct launch_mailbox, check) / 4; i++)
        s = (s ^ w[i]) * 0x01000193u;
    return s;
}

/* 1 if the mailbox was written by the launcher or an app since power-on */
static int launch_valid(void)
{
    return launch_box->magic == LAUNCH_MAGIC && launch_box->check == launch_sum();
}

static void launch_write(unsigned cmd, const char *name, const uint8_t *hdr)
{
    unsigned i;
    launch_box->magic = LAUNCH_MAGIC;
    launch_box->cmd = cmd;
    if (name)
        for (i = 0; i < 16; i++)
            launch_box->name[i] = i < 15 && name[i] ? name[i] : 0;
    if (hdr)
        for (i = 0; i < 32; i++)
            launch_box->hdr[i] = hdr[i];
    launch_box->check = launch_sum();
}

/* The app's own folder (2026-11-18): an app is a bundle, a folder that holds its NAME.APP
 * and everything of its own (SYNTH/: SYNTH.APP, its sounds, and DATA/ that the app writes:
 * songs, settings). Any folder name: SYNTH1/ and SYNTH2/ are two copies, each with its own data. The
 * launcher writes the app's file here as it starts one ("1:/SYNTH/SYNTH.APP", "0:/SYNTH1/SYNTH.APP" on
 * a stick), and clears it for an app in the root or one sent over SysEx; the app reads its folder
 * with launch_home(). A convenience, not a wall: an app could still open any file. A record of its
 * own, not the mailbox's 16-byte name, so launchers and apps from before it still work together:
 * no record (an older launcher, a RAM run) and the app uses its default folder. */
#define LAUNCH_HOME_REC     0xC17FF400u
#define LAUNCH_HOME_MAGIC   0x454D4F48u     /* "HOME" */
#define LAUNCH_HOME_LEN     48

struct launch_home_rec {
    uint32_t magic;
    char file[LAUNCH_HOME_LEN];             /* the app's file, with its drive: "1:/SYNTH/SYNTH.APP"; "" none */
    uint32_t check;
};

#define launch_home_r   ((volatile struct launch_home_rec *)LAUNCH_HOME_REC)

static uint32_t launch_home_sum(void)
{
    const volatile uint32_t *w = (const volatile uint32_t *)LAUNCH_HOME_REC;
    uint32_t s = 0x2545F491u;
    unsigned i;
    for (i = 0; i < offsetof(struct launch_home_rec, check) / 4; i++)
        s = (s ^ w[i]) * 0x01000193u;
    return s;
}

/* The launcher, starting an app: its file ("1:/SYNTH/SYNTH.APP"), or 0 for none */
static void launch_home_set(const char *file)
{
    unsigned i;
    for (i = 0; i < LAUNCH_HOME_LEN; i++)
        launch_home_r->file[i] = file && i < LAUNCH_HOME_LEN - 1 && file[i] ? file[i] : 0;
    for (i = 0; file && file[i] && i < LAUNCH_HOME_LEN - 1; i++)
        ;
    launch_home_r->magic = file && file[0] && (!file[i] || i < LAUNCH_HOME_LEN - 1) ? LAUNCH_HOME_MAGIC : 0;
    launch_home_r->check = launch_home_sum();
}

/* The app's file as the launcher wrote it ("1:/SYNTH/SYNTH.APP") into f; 0 if none */
static int launch_home_file(char *f, unsigned n)
{
    unsigned i;
    if (launch_home_r->magic != LAUNCH_HOME_MAGIC || launch_home_r->check != launch_home_sum()
            || launch_home_r->file[LAUNCH_HOME_LEN - 1] || launch_home_r->file[1] != ':')
        return 0;
    for (i = 0; i < n && (i == 0 || f[i - 1]); i++)
        f[i] = launch_home_r->file[i];
    return n && !f[i - 1];
}

/* The app: its folder ("1:/SYNTH", no slash at the end) into dir; 0 if the launcher said none, or
 * the app is in a root (then the app's default). */
static int launch_home(char *dir, unsigned n)
{
    char f[LAUNCH_HOME_LEN];
    unsigned i, slash = 0;
    if (!launch_home_file(f, sizeof f))
        return 0;
    for (i = 0; f[i]; i++)
        if (f[i] == '/')
            slash = i;
    if (slash < 4 || slash + 1 > n)         /* "1:/X": a folder at least */
        return 0;
    for (i = 0; i < slash; i++)
        dir[i] = f[i];
    dir[slash] = 0;
    return 1;
}

/* Going back to an app as it was (sdk/resume.h). An app that can be resumed leaves this as it
 * goes to the menu: where to come back in, and its name. Its memory (0xC1800000-0xC3F00000)
 * is still as it left it while the launcher only shows the menu (measured 2026-11-15); the
 * launcher clears the record before anything goes into that memory (an app loaded from the
 * disk or over SysEx), and the app clears it as it comes back (so a hang after that can't be
 * resumed into). Noise after power-on fails the check. */
#define LAUNCH_RESUME_REC   0xC17FF300u
#define LAUNCH_RESUME_MAGIC 0x4D555352u     /* "RSUM" */

struct launch_resume {
    uint32_t magic, entry;                  /* entry: the app's resume_entry (no arguments) */
    char name[16];                          /* as in the mailbox: "SYNTH.APP" */
    uint32_t code;                          /* a sum of the code at entry: still that app's? */
    uint32_t check;
};

#define launch_res      ((volatile struct launch_resume *)LAUNCH_RESUME_REC)

static uint32_t launch_resume_sum(void)
{
    const volatile uint32_t *w = (const volatile uint32_t *)LAUNCH_RESUME_REC;
    uint32_t s = 0x7F4A7C15u;
    unsigned i;
    for (i = 0; i < offsetof(struct launch_resume, check) / 4; i++)
        s = (s ^ w[i]) * 0x01000193u;
    return s;
}

static uint32_t launch_resume_code(uint32_t entry)
{
    const volatile uint32_t *c = (const volatile uint32_t *)entry;
    uint32_t s = 0;
    unsigned i;
    for (i = 0; i < 8; i++)
        s = (s ^ c[i]) * 0x01000193u;
    return s;
}

/* The app to go back to, or 0: its name. Also checks the code is still there (an app that
 * started since, built before the record, doesn't clear it; every app now does, app_begin). */
static const char *launch_resumable(void)
{
    if (launch_res->magic != LAUNCH_RESUME_MAGIC || launch_res->check != launch_resume_sum()
            || launch_res->entry < 0xC1800000u || launch_res->entry >= 0xC3F00000u - 32 || launch_res->name[15]
            || launch_res->code != launch_resume_code(launch_res->entry))
        return 0;
    return (const char *)launch_res->name;
}

static void launch_resume_clear(void)
{
    launch_res->magic = 0;
}

static void launch_resume_note(uint32_t entry, const char *name)
{
    unsigned i;
    launch_res->magic = LAUNCH_RESUME_MAGIC;
    launch_res->entry = entry;
    for (i = 0; i < 16; i++)
        launch_res->name[i] = i < 15 && name[i] ? name[i] : 0;
    launch_res->code = launch_resume_code(entry);
    launch_res->check = launch_resume_sum();
}

/* An app asks for the menu or a restart; keeps the name and header if none is given. */
static void launch_request(unsigned cmd, const char *name)
{
    if (!launch_valid())
        launch_write(LAUNCH_NONE, "APP.BIN", 0);
    launch_write(cmd, name, 0);
}

/* The running app's file name ("APP.BIN" when there is no launcher). */
static void launch_running(char *name)
{
    unsigned i;
    for (i = 0; i < 16; i++)
        name[i] = launch_valid() ? launch_box->name[i] : "APP.BIN"[i < 7 ? i : 7];
    name[15] = 0;
}

#ifndef LAUNCH_BOX_ONLY
#define LAUNCH_LOADER_LOW   0xC141B480u     /* where the loader is linked (loader/, make image) */
#define LAUNCH_LOADER_HIGH  0xC1800000u

/* The flashed firmware's entry point, if it is the loader; 0 otherwise (Sonicware's or another
 * firmware: nothing to go back to). */
static uint32_t launch_loader_entry(void)
{
    uint8_t h[28];
    uint32_t e;
    if (!spiflash_read(0x100000, h, sizeof h) || h[0] != 'm' || h[1] != 'm' || h[2] != 't' || h[3] != 'd')
        return 0;
    e = h[24] | h[25] << 8 | h[26] << 16 | (uint32_t)h[27] << 24;
    if (e < LAUNCH_LOADER_LOW || e >= LAUNCH_LOADER_HIGH)
        return 0;
    launch_entry_note(e);                   /* for start.c's guard */
    return e;
}

/* Start the loader (which loads APP.BIN: the launcher, or the app itself without one).
 * The app must have stopped its DMA and USB first. Returns only if there is no loader. */
static void launch_to_loader(void)
{
    uint32_t e = launch_loader_entry();
    if (e) {
        REG32(0x01845040) = 1;              /* L1DWB, L2WB: what is cached into memory first, */
        while (REG32(0x01845040) & 1)       /* so an app left for the menu is all in DDR (resume.h) */
            ;
        REG32(0x01845000) = 1;
        while (REG32(0x01845000) & 1)
            ;
        /* No L1PINV here: the loader's code is as the boot put it (nothing writes there; the
         * biggest app's pool stopped 46 KB below), so L1P can't hold stale lines of it, and the loader
         * invalidates L1P itself before it starts what it loaded (loader/loader.c). */
        ((void (*)(void))e)();              /* _c_int00: its own stack, data, then main */
    }
}
#endif
