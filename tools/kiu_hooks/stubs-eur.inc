@ EUR original code (code.bin md5 b107c9b1): what the literals of stubs.s name.
        .equ    IMAGE_VERSION,  8
        .equ    MAILBOX,        0x00C95F00  @ the cave's last 0x100 bytes
        .equ    ACTOR_VTABLE,   0x00CA046C  @ the game's generic actor
        .equ    SINK_CONTINUE,  0x006340A0  @ the camera hand-over's second instruction
        .equ    SPAWN,          0x00485638  @ the bullet spawn
        .equ    PATH_RESTART,   0x003E8CDC  @ the path end's "fly it again" code
        .equ    PATH_VANISH,    0x003E8D00  @ the path end's vanish code
        .equ    SHADOW_CONTINUE, 0x0057B058 @ the round shadow's second instruction
        .equ    FOV_CONTINUE,   0x0045E050  @ the camera node angle setter's second instruction
        .equ    FADE_CONTINUE,  0x0048C614  @ the second instruction of clearing a script's works
        .equ    WAIT_VTABLE,    0x00D0CA70  @ a script's wait command
        .equ    FADE_VTABLE,    0x00D0C980  @ a script's screen fade command
        .equ    WAIT_KEY,       0x00D66E20  @ the works map's key for a wait's work
        .equ    FADES,          0x00D63620  @ the screen fades (a pointer)
        .equ    DASH_CONTINUE,  0x00610040  @ after the flick's decision
        .equ    DODGE_CONTINUE, 0x004E3780  @ after the read of a flight's dodge request
        .equ    WAY_CONTINUE,   0x004E37E8  @ after the load of the wanted velocity
        .equ    FLASH_CONTINUE, 0x00539008  @ after the test of a shot's flash id
