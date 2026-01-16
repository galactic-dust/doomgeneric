/*
 * doomgeneric for Razor OS
 * 
 * This is the platform-specific backend for running Doom on Razor OS.
 */

#include "doomkeys.h"
#include "doomgeneric.h"

#include <stdint.h>

/* Razor OS syscalls and types */
typedef struct {
    uint64_t addr;
    uint32_t width;
    uint32_t height;
    uint32_t pitch;
    uint32_t bpp;
} fb_info_t;

/* Syscall numbers */
#define SYS_EXIT        0
#define SYS_WRITE       1
#define SYS_READ        2
#define SYS_SLEEP       5
#define SYS_OPEN        12
#define SYS_CLOSE       13
#define SYS_LSEEK       14
#define SYS_GETTIME     19
#define SYS_GETFB       20
#define SYS_GETKEY      21
#define SYS_POLLKEY     22
#define SYS_SETFULLSCREEN 23
#define SYS_DEBUG       24
#define SYS_GETKEYSTATES 25

/* Scancodes for game controls (Set 1 scancodes) */
#define SC_ESC      0x01
#define SC_1        0x02
#define SC_2        0x03
#define SC_3        0x04
#define SC_4        0x05
#define SC_5        0x06
#define SC_6        0x07
#define SC_7        0x08
#define SC_TAB      0x0F
#define SC_Q        0x10   /* A on AZERTY */
#define SC_W        0x11   /* Z on AZERTY - Forward */
#define SC_E        0x12
#define SC_R        0x13
#define SC_T        0x14
#define SC_Y        0x15   /* Y key - for quit confirmation */
#define SC_N        0x31   /* N key - for quit cancel */
#define SC_A        0x1E   /* Q on AZERTY */
#define SC_S        0x1F   /* S - Backward */
#define SC_D        0x20   /* D - Right */
#define SC_F        0x21
#define SC_Z        0x2C   /* W on AZERTY */
#define SC_X        0x2D   /* Fire */
#define SC_C        0x2E   /* Fire alt */
#define SC_LSHIFT   0x2A
#define SC_RSHIFT   0x36
#define SC_LCTRL    0x1D
#define SC_SPACE    0x39
#define SC_ENTER    0x1C
#define SC_COMMA    0x33
#define SC_PERIOD   0x34
/* Extended keys (E0 prefix) - stored at 0x80 | scancode */
#define SC_UP       (0x80 | 0x48)
#define SC_DOWN     (0x80 | 0x50)
#define SC_LEFT     (0x80 | 0x4B)
#define SC_RIGHT    (0x80 | 0x4D)
#define SC_RCTRL    (0x80 | 0x1D)

/* Inline syscall helpers */
static inline int64_t syscall0(uint64_t num) {
    int64_t ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(num) : "rcx", "r11", "memory");
    return ret;
}

static inline int64_t syscall1(uint64_t num, uint64_t a1) {
    int64_t ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(num), "D"(a1) : "rcx", "r11", "memory");
    return ret;
}

static inline int64_t syscall2(uint64_t num, uint64_t a1, uint64_t a2) {
    int64_t ret;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(num), "D"(a1), "S"(a2) : "rcx", "r11", "memory");
    return ret;
}

static inline int64_t syscall3(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3) {
    int64_t ret;
    register uint64_t r10 __asm__("r10") = a3;
    __asm__ volatile("syscall" : "=a"(ret) : "a"(num), "D"(a1), "S"(a2), "r"(r10) : "rcx", "r11", "memory");
    return ret;
}

/* Razor OS API wrappers */
static int getfb(fb_info_t *fb) { return (int)syscall1(SYS_GETFB, (uint64_t)fb); }
static void setfullscreen(int fs) { syscall1(SYS_SETFULLSCREEN, fs); }
static int pollkey(void) { return (int)syscall0(SYS_POLLKEY); }
static int getkey(void) { return (int)syscall0(SYS_GETKEY); }
static uint64_t gettime(void) { return syscall0(SYS_GETTIME); }
static void msleep(uint32_t ms) { syscall1(SYS_SLEEP, ms); }
static void razor_exit(int code) { syscall1(SYS_EXIT, code); }
static void getkeystates(uint8_t *buffer) { syscall1(SYS_GETKEYSTATES, (uint64_t)buffer); }

/* Key state tracking */
static uint8_t current_key_states[256];
static uint8_t previous_key_states[256];

/* Screen info */
static fb_info_t fb;
static uint32_t *framebuffer;
static uint32_t fb_pitch_px;
static uint64_t start_time;

/* Key queue */
#define KEYQUEUE_SIZE 64
static uint16_t key_queue[KEYQUEUE_SIZE];
static uint32_t key_queue_read = 0;
static uint32_t key_queue_write = 0;

static void queue_key(int pressed, unsigned char key) {
    uint32_t next = (key_queue_write + 1) % KEYQUEUE_SIZE;
    if (next != key_queue_read) {  /* Don't overflow */
        key_queue[key_queue_write] = (pressed << 8) | key;
        key_queue_write = next;
    }
}

/* Convert Razor OS key to Doom key */
static unsigned char convert_to_doom_key(int key) {
    switch (key) {
        case '\n': case '\r': return KEY_ENTER;
        case 27:   return KEY_ESCAPE;  /* ESC */
        case '\t': return KEY_TAB;
        
        /* ZQSD controls (French keyboard) mapped to arrows */
        case 'z': case 'Z': return KEY_UPARROW;
        case 's': case 'S': return KEY_DOWNARROW;
        case 'q': case 'Q': return KEY_LEFTARROW;
        case 'd': case 'D': return KEY_RIGHTARROW;
        
        /* WASD controls (US keyboard) */
        case 'w': case 'W': return KEY_UPARROW;
        case 'a': case 'A': return KEY_STRAFE_L;
        
        /* Action keys */
        case ' ':  return KEY_USE;
        case 'e': case 'E': return KEY_USE;
        case 'x': case 'X': return KEY_FIRE;
        case 'c': case 'C': return KEY_FIRE;
        
        /* Comma/period for strafe */
        case ',': case '<': return KEY_STRAFE_L;
        case '.': case '>': return KEY_STRAFE_R;
        
        /* Weapon selection */
        case '1': return '1';
        case '2': return '2';
        case '3': return '3';
        case '4': return '4';
        case '5': return '5';
        case '6': return '6';
        case '7': return '7';
        
        default:
            if (key >= 'a' && key <= 'z') return key;
            if (key >= 'A' && key <= 'Z') return key - 'A' + 'a';
            return key;
    }
}

/* Scancode to Doom key mapping table entry */
typedef struct {
    uint8_t scancode;
    unsigned char doom_key;
} scancode_map_t;

/* Map scancodes to Doom keys */
static const scancode_map_t scancode_map[] = {
    { SC_ESC,    KEY_ESCAPE },
    { SC_ENTER,  KEY_ENTER },
    { SC_TAB,    KEY_TAB },
    { SC_SPACE,  KEY_USE },
    
    /* Arrow keys */
    { SC_UP,     KEY_UPARROW },
    { SC_DOWN,   KEY_DOWNARROW },
    { SC_LEFT,   KEY_LEFTARROW },
    { SC_RIGHT,  KEY_RIGHTARROW },
    
    /* ZQSD (AZERTY) - physical keys for movement
     * SC_W (0x11) = Z on AZERTY = forward
     * SC_S (0x1F) = S on AZERTY = backward  
     * SC_A (0x1E) = Q on AZERTY = turn left
     * SC_D (0x20) = D on AZERTY = turn right */
    { SC_W,      KEY_UPARROW },     /* Z on AZERTY = forward */
    { SC_S,      KEY_DOWNARROW },   /* S = backward */
    { SC_A,      KEY_LEFTARROW },   /* Q on AZERTY = turn left */
    { SC_D,      KEY_RIGHTARROW },  /* D = turn right */
    
    /* Extra keys */
    { SC_Q,      KEY_STRAFE_L },    /* A on AZERTY = strafe left */
    { SC_E,      KEY_STRAFE_R },    /* E = strafe right */
    
    /* Fire keys */
    { SC_X,      KEY_FIRE },
    { SC_C,      KEY_FIRE },
    { SC_LCTRL,  KEY_FIRE },
    { SC_RCTRL,  KEY_FIRE },
    
    /* Run */
    { SC_LSHIFT, KEY_RSHIFT },
    { SC_RSHIFT, KEY_RSHIFT },
    
    /* Weapon selection */
    { SC_1,      '1' },
    { SC_2,      '2' },
    { SC_3,      '3' },
    { SC_4,      '4' },
    { SC_5,      '5' },
    { SC_6,      '6' },
    { SC_7,      '7' },
    
    /* Strafe keys */
    { SC_COMMA,  KEY_STRAFE_L },
    { SC_PERIOD, KEY_STRAFE_R },
    
    /* Yes/No for quit confirmation */
    { SC_Y,      'y' },
    { SC_N,      'n' },
    
    { 0, 0 }  /* End marker */
};

/* Handle keyboard input using scancode-based key state tracking.
 * This allows for instant key response and multiple simultaneous keys. */
static void handle_keyboard(void) {
    /* Get current key states from kernel */
    getkeystates(current_key_states);
    
    /* Process scancode map - check each mapped key */
    for (const scancode_map_t *m = scancode_map; m->scancode != 0; m++) {
        int pressed = current_key_states[m->scancode];
        int was_pressed = previous_key_states[m->scancode];
        
        if (pressed && !was_pressed) {
            /* Key just pressed */
            queue_key(1, m->doom_key);
        } else if (!pressed && was_pressed) {
            /* Key just released */
            queue_key(0, m->doom_key);
        }
    }
    
    /* Copy current states to previous for next frame */
    for (int i = 0; i < 256; i++) {
        previous_key_states[i] = current_key_states[i];
    }
}

/* Simple debug print via SYS_DEBUG syscall to serial */
static void debug_print(const char *s) {
    int len = 0;
    while (s[len]) len++;
    syscall2(SYS_DEBUG, (uint64_t)s, len);  /* Output to serial via kernel */
}

/* DG_Init - Initialize Razor OS backend */
void DG_Init(void) {
    debug_print("DG_Init: Starting...\n");
    
    if (getfb(&fb) < 0) {
        debug_print("DG_Init: Failed to get framebuffer!\n");
        razor_exit(1);
    }
    
    debug_print("DG_Init: Got framebuffer\n");
    
    framebuffer = (uint32_t *)fb.addr;
    fb_pitch_px = fb.pitch / 4;
    start_time = gettime();
    
    /* Enter fullscreen exclusive mode for responsive input */
    setfullscreen(1);
    
    debug_print("DG_Init: Fullscreen enabled\n");
    
    /* Clear key queue and key state arrays */
    key_queue_read = 0;
    key_queue_write = 0;
    for (int i = 0; i < 256; i++) {
        current_key_states[i] = 0;
        previous_key_states[i] = 0;
    }
    
    debug_print("DG_Init: Done!\n");
}

/* DG_DrawFrame - Copy Doom's screen buffer to framebuffer */
void DG_DrawFrame(void) {
    static int frame_count = 0;
    
    handle_keyboard();
    
    if (!DG_ScreenBuffer || !framebuffer) {
        if (frame_count == 0) {
            debug_print("DG_DrawFrame: No buffer!\n");
        }
        return;
    }
    
    if (frame_count == 0) {
        char buf[128];
        int i = 0;
        const char *prefix = "DG_DrawFrame: fb=0x";
        while (*prefix) buf[i++] = *prefix++;
        
        /* Convert framebuffer address to hex */
        uint64_t addr = (uint64_t)framebuffer;
        char hex[17];
        int h = 16;
        hex[h] = 0;
        while (h-- > 0) {
            int d = addr & 0xF;
            hex[h] = (d < 10) ? '0' + d : 'a' + d - 10;
            addr >>= 4;
        }
        for (h = 0; hex[h]; h++) buf[i++] = hex[h];
        buf[i++] = '\n';
        buf[i] = 0;
        debug_print(buf);
    }
    frame_count++;
    
    /* Calculate scaling and centering */
    int scale_x = fb.width / DOOMGENERIC_RESX;
    int scale_y = fb.height / DOOMGENERIC_RESY;
    int scale = (scale_x < scale_y) ? scale_x : scale_y;
    if (scale < 1) scale = 1;
    
    int offset_x = (fb.width - DOOMGENERIC_RESX * scale) / 2;
    int offset_y = (fb.height - DOOMGENERIC_RESY * scale) / 2;
    
    /* Clear borders if needed (only first frame) */
    static int first_frame = 1;
    if (first_frame) {
        for (uint32_t y = 0; y < fb.height; y++) {
            for (uint32_t x = 0; x < fb.width; x++) {
                framebuffer[y * fb_pitch_px + x] = 0xFF000000;
            }
        }
        first_frame = 0;
    }
    
    /* Scale and copy Doom buffer to framebuffer */
    if (scale == 1) {
        /* No scaling - direct copy */
        for (int y = 0; y < DOOMGENERIC_RESY; y++) {
            uint32_t *src = &DG_ScreenBuffer[y * DOOMGENERIC_RESX];
            uint32_t *dst = &framebuffer[(y + offset_y) * fb_pitch_px + offset_x];
            for (int x = 0; x < DOOMGENERIC_RESX; x++) {
                dst[x] = src[x];
            }
        }
    } else {
        /* Scale up */
        for (int y = 0; y < DOOMGENERIC_RESY; y++) {
            for (int sy = 0; sy < scale; sy++) {
                uint32_t *src = &DG_ScreenBuffer[y * DOOMGENERIC_RESX];
                uint32_t *dst = &framebuffer[(y * scale + sy + offset_y) * fb_pitch_px + offset_x];
                for (int x = 0; x < DOOMGENERIC_RESX; x++) {
                    uint32_t pixel = src[x];
                    for (int sx = 0; sx < scale; sx++) {
                        dst[x * scale + sx] = pixel;
                    }
                }
            }
        }
    }
}

/* DG_SleepMs - Sleep for milliseconds */
void DG_SleepMs(uint32_t ms) {
    msleep(ms);
}

/* DG_GetTicksMs - Get milliseconds since start */
uint32_t DG_GetTicksMs(void) {
    static int first = 1;
    uint64_t now = gettime();
    uint32_t elapsed = (uint32_t)(now - start_time);
    if (first) {
        char buf[80];
        /* Simple debug: print now and start_time */
        debug_print("DG_GetTicksMs: start=");
        /* Simple print of values */
        debug_print(" called\n");
        first = 0;
    }
    return elapsed;
}

/* DG_GetKey - Get next key event */
int DG_GetKey(int *pressed, unsigned char *doom_key) {
    /* First handle any pending keyboard input */
    handle_keyboard();
    
    if (key_queue_read == key_queue_write) {
        return 0;  /* Queue empty */
    }
    
    uint16_t key_data = key_queue[key_queue_read];
    key_queue_read = (key_queue_read + 1) % KEYQUEUE_SIZE;
    
    *pressed = (key_data >> 8) & 1;
    *doom_key = key_data & 0xFF;
    
    return 1;
}

/* DG_SetWindowTitle - Not needed for fullscreen */
void DG_SetWindowTitle(const char *title) {
    (void)title;
}

/* External function from doomgeneric.c */
void doomgeneric_Create(int argc, char **argv);
void doomgeneric_Tick(void);

/* _start - Entry point for Razor OS */
void _start(void) {
    debug_print("Doom: Entry point reached\n");
    
    /* Get argc/argv from registers (System V ABI) */
    register long argc_reg __asm__("rdi");
    register char **argv_reg __asm__("rsi");
    
    int argc = (int)argc_reg;
    char **argv = argv_reg;
    
    /* Always use these args for WAD location on FAT16 (uppercase) */
    static char *default_argv[] = { "doom", "-iwad", "DOOM1.WAD", 0 };
    argc = 3;
    argv = default_argv;
    
    debug_print("Doom: Calling doomgeneric_Create\n");
    
    /* Initialize Doom */
    doomgeneric_Create(argc, argv);
    
    debug_print("Doom: Starting main loop\n");
    
    /* Main game loop - call doomgeneric_Tick forever */
    while (1) {
        doomgeneric_Tick();
    }
    
    /* Should never return, but just in case */
    syscall1(SYS_EXIT, 0);
    __builtin_unreachable();
}
