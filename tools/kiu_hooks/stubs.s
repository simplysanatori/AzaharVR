@ Kid Icarus: Uprising (EUR, title 0004000000030200, original code): the stubs the app puts in
@ the game's code cave (the unused tail of the text segment, 0xC95370-0xC96000) and reaches by
@ patching one instruction each (src/frame_xr/input/kiu_hooks.h; KIU_HOOKS.md beside it).
@
@ This file is the source of src/frame_xr/input/kiu_hooks_stubs.h (gen.sh writes it, check.sh
@ compares them and runs the stubs under qemu-arm). ARM state, ARMv6K + VFPv2, no relocations:
@ every address outside the image is a literal, so the words are the same wherever the image is.
@
@ The stubs read the mailbox (kiu_hooks.h, Mailbox) through a register, never pc-relative, so no
@ CPU core can take its values for constants. They never write the cave: what they change goes
@ through the pointers the game passed. They keep every register the game may still need.

        .syntax unified
        .arch   armv6k
        .fpu    vfpv2
        .arm
        .text

@ ---- The mailbox: offsets from its base (the app writes it at each VBlank) ----
        .equ    MB_MAGIC,          0x00    @ u32 'KIUM'
        .equ    MB_SERIAL,         0x04    @ u32 VBlanks written (for a log)
        .equ    MB_PLAYER,         0x08    @ u32 the local player's actor, 0: none
        .equ    MB_EYE_NODE,       0x0C    @ u32 the camera node handed to the sink for the player's view
        .equ    MB_EYE_FLAGS,      0x10    @ u32 bit 0: replace the eye
        .equ    MB_EYE_OFFSET,     0x14    @ f32 x3, world axes: eye = the player's world position + this
        .equ    MB_SHOT_FLAGS,     0x20    @ u32 bit 0: rotate, bit 1: move the start, bit 2: no lock target, bit 3: the rotation is the aim itself
        .equ    MB_SHOT_ROTATION,  0x24    @ f32 x4 quaternion x y z w: q' = rotation * q (bit 3: rotation * conj(the game's aim) * q)
        .equ    MB_SHOT_FRAME,     0x34    @ f32 x4 quaternion: the player's parent's rotation (identity on land)
        .equ    MB_SHOT_OFFSET,    0x44    @ f32 x3: start = frame * the player's local position + this
        .equ    MB_KEEP_SECONDS,   0x50    @ f32: a passed flier younger than this flies its path again
        .equ    MB_WIDE_NODE,      0x54    @ u32 the scene camera node whose angle and shape are the app's, 0: none
        .equ    MB_WIDE_FOV,       0x58    @ f32 its angle up and down, radians
        .equ    MB_WIDE_ASPECT,    0x5C    @ f32 its width over its height
        .equ    MB_WIDE_GAME_ASPECT, 0x60  @ f32 the game's own shape for it (the app puts it back; no stub reads it)
        .equ    MB_DODGE_FLAGS,    0x64    @ u32 the player asks for a dash or a dodge: bit 0 on land, bit 1 in the air
        .equ    MB_DODGE_PAD,      0x68    @ u32 the local player's pad (0x60FEEC's r0)
        .equ    MB_DODGE_X,        0x6C    @ f32 the way an air dodge goes with no lean: right,
        .equ    MB_DODGE_Y,        0x70    @ f32 and up (a unit vector)
        .equ    MB_NO_FLASH,       0x74    @ u32 not 0: the player's shots make no muzzle flash
        .equ    MB_SIZE,           0x78
        .equ    DODGE_LAND,        1
        .equ    DODGE_AIR,         2

        .equ    EYE_ON,            1
        .equ    SHOT_ROTATE,       1
        .equ    SHOT_MOVE,         2
        .equ    SHOT_NO_TARGET,    4
        .equ    SHOT_ABSOLUTE,     8       @ with SHOT_ROTATE: the rotation replaces the game's own aim

@ ---- The game ----
        .equ    ACTOR_WORLD_POS,   0x54    @ f32 x3
        .equ    ACTOR_LOCAL_POS,   0x74    @ f32 x3, in the parent's frame
        .equ    TRANSFORM_POS,     0x14    @ the camera hand-over's transform: f32 x3
        .equ    PATH_STATE_TIME,   0x34    @ a flier's path state: f32 seconds since it entered it
        .equ    SHADOW_ACTOR,      0x30    @ the round shadow's caller (a movement state): its actor
        .equ    NODE_FOV,          0x3C    @ a camera node: its projection's angle up and down (f32, radians)
        .equ    NODE_ASPECT,       0x40    @ and its width over its height (f32)
        .equ    NODE_FLAGS,        0x6C    @ its flags: the setter clears NODE_DIRTY when the angle changes
        .equ    NODE_DIRTY,        0x5C    @ (the projection and what is made from it are built again)

@ A gimmick's script (its works map: the script runner + 0xC) and the screen's fades, as fade_stub
@ reads them. What they are was learnt from UprisingHack (MIT, THIRD_PARTY_NOTICES.md).
        .equ    WORKS_ROOT,        0x08    @ the map's root node; its end is the map + 4
        .equ    WORKS_COMMAND,     0x28    @ the runner's current command
        .equ    COMMAND_NEXT,      0x08    @ a command: the next one's node, whose first word is the command
        .equ    NODE_LEFT,         0x08    @ a node of the map: its smaller side,
        .equ    NODE_RIGHT,        0x0C    @ its larger side,
        .equ    NODE_REAL,         0x10    @ u8, 0 on the map's end,
        .equ    NODE_KEY,          0x14    @ its key; its first word is its work + 4
        .equ    WORK_LEFT,         0x24    @ a wait's work: f32 frames left (a NaN once done)
        .equ    FADE_KIND,         0x10    @ the fade command: u8 0 from white, 1 from black, else a colour,
        .equ    FADE_SLOT,         0x11    @ u8 its slot,
        .equ    FADE_SCREEN,       0x12    @ u8 its screen,
        .equ    FADE_FRAMES,       0x14    @ f32 its length in frames,
        .equ    FADE_IN,           0x18    @ u8 whether it fades in
        .equ    FADES_SCREENS,     0xB8    @ the screen fades: a fader a screen
        .equ    SLOT_COLOUR,       0x20    @ a fader's slot (0x48 bytes each): the scripts' colour,
        .equ    SLOT_TARGET,       0x40    @ f32 how covered the screen ends (0 clear),
        .equ    SLOT_SPEED,        0x50    @ f32 and its change a frame

@ What the dodge stubs read and write (which of these is what was learnt from UprisingHack, MIT).
        .equ    PAD_LEAN_X,        0x64    @ a pad: f32 the Circle Pad's lean, right,
        .equ    PAD_LEAN_Y,        0x68    @ and back
        .equ    HELD_WAYS,         0x1E    @ its held bits: 2 right, 4 left, 8 forward, 0x10 back,
        .equ    HELD_DASH,         0x800   @ and the flick that dashes
        .equ    FLIGHT_ACTOR,      0x30    @ a flight's controller: its actor,
        .equ    FLIGHT_WANTED,     0x48    @ the velocity the stick asks for (right, up, on),
        .equ    FLIGHT_BLOCK,      0x80    @ f32 no dodge while above 0
        .equ    FLIGHT_REQUEST,    0x28    @ the flight state: u8 a dodge asked for, 1 left, 2 right

        .global image_start, eye_stub, shot_stub, keep_stub, shadow_stub, fov_stub, fade_stub, dash_stub, dodge_stub, dodge_way_stub, flash_stub, image_end
image_start:
        .ascii  "KIUH"                  @ the image's tag
        .word   IMAGE_VERSION

@ ---- The eye: entered by `b eye_stub` at 0x63409C, the first instruction of the function that
@ hands a camera's transform to the scene (r0 = camera node, r2 = transform: quaternion at +4,
@ position at +0x14; once per game frame, land and air). Replaces the position by the player's
@ world position plus the mailbox offset when the eye is on, the node is the player's and the
@ actor is still an actor. The orientation stays the game's.
@ Free here: r1, r12 and s0-s6 (the function writes them before it reads them), r4 and r5 after
@ the push (saved by it; written at 0x6340A4 and 0x6340BC before any read), the flags.
eye_stub:
        push    {r4, r5, r6, lr}        @ the instruction replaced at 0x63409C
        ldr     r12, lit_mailbox
        ldr     r1, [r12, #MB_EYE_FLAGS]
        tst     r1, #EYE_ON
        beq     1f
        ldr     r1, [r12, #MB_EYE_NODE]
        cmp     r1, r0
        bne     1f
        ldr     r1, [r12, #MB_PLAYER]
        cmp     r1, #0
        beq     1f
        ldr     r4, [r1]
        ldr     r5, lit_actor_vtable
        cmp     r4, r5
        bne     1f
        add     r1, r1, #ACTOR_WORLD_POS
        vldmia  r1, {s0-s2}             @ the player's world position, as of this game frame
        add     r1, r12, #MB_EYE_OFFSET
        vldmia  r1, {s3-s5}
        vadd.f32 s0, s0, s3
        vadd.f32 s1, s1, s4
        vadd.f32 s2, s2, s5
        add     r1, r2, #TRANSFORM_POS
        vstmia  r1, {s0-s2}
1:      ldr     pc, lit_sink_continue   @ 0x6340A0, the function's second instruction

@ ---- The shot: entered by `bl shot_stub` at 0x5043E4 in place of `bl 0x485638` (the bullet
@ spawn): r0 = result, r1 = actor manager, r2 = the owner's actor, r3 = 0x20, s0 = a float
@ argument, [sp+4] = quaternion* (x y z w; forward = it applied to +Z), [sp+8] = position*
@ (3 floats), [sp+0xC] = the lock target's handle, lr = 0x5043E8. For the local player's shots
@ only: turns the quaternion by the mailbox rotation (each bullet's own, so scatter and fans
@ stay; with SHOT_ABSOLUTE the game's own aim is taken out first, so the rotation is the aim
@ itself), replaces the position by the player's own position in the spawn's space plus the mailbox
@ offset, optionally clears the target; then goes on to 0x485638 with every register, sp and lr
@ as the game set them. Free here: r12 and the flags only; everything else is saved.
        .equ    SHOT_SAVED,        72      @ push {r4, r5} + vpush {d0-d7}
        .equ    SHOT_BASE,         0x70    @ the caller's frame (0x503F8C): its aim quaternion before
                                           @ each bullet's scatter (x y z w; written through the
                                           @ fourth argument of the shooter's aim call at 0x504014)
shot_stub:
        ldr     r12, lit_mailbox
        push    {r4, r5}
        ldr     r4, [r12, #MB_SHOT_FLAGS]
        cmp     r4, #0
        beq     9f
        ldr     r5, [r12, #MB_PLAYER]
        cmp     r5, r2
        bne     9f
        vpush   {d0-d7}
        tst     r4, #SHOT_ROTATE
        beq     2f
        @ q' = a * b, a = the mailbox rotation (s0-s3 = x y z w), b = the game's (s4-s7)
        add     r5, r12, #MB_SHOT_ROTATION
        vldmia  r5, {s0-s3}
        ldr     r5, [sp, #SHOT_SAVED + 4]
        vldmia  r5, {s4-s7}
        tst     r4, #SHOT_ABSOLUTE
        beq     1f
        @ b := conj(c) * b, c = the game's aim before scatter (s8-s11 = x y z w): what is left
        @ is the bullet's own scatter and the weapon's tilt, in the aim's axes
        add     r5, sp, #SHOT_SAVED + SHOT_BASE
        vldmia  r5, {s8-s11}
        vmul.f32 s12, s11, s4           @ x = cw bx - cx bw - cy bz + cz by
        vmls.f32 s12, s8, s7
        vmls.f32 s12, s9, s6
        vmla.f32 s12, s10, s5
        vmul.f32 s13, s11, s5           @ y = cw by + cx bz - cy bw - cz bx
        vmla.f32 s13, s8, s6
        vmls.f32 s13, s9, s7
        vmls.f32 s13, s10, s4
        vmul.f32 s14, s11, s6           @ z = cw bz - cx by + cy bx - cz bw
        vmls.f32 s14, s8, s5
        vmla.f32 s14, s9, s4
        vmls.f32 s14, s10, s7
        vmul.f32 s15, s11, s7           @ w = cw bw + cx bx + cy by + cz bz
        vmla.f32 s15, s8, s4
        vmla.f32 s15, s9, s5
        vmla.f32 s15, s10, s6
        vmov.f32 s4, s12
        vmov.f32 s5, s13
        vmov.f32 s6, s14
        vmov.f32 s7, s15
        ldr     r5, [sp, #SHOT_SAVED + 4]
1:      vmul.f32 s8, s3, s4             @ x = aw bx + ax bw + ay bz - az by
        vmla.f32 s8, s0, s7
        vmla.f32 s8, s1, s6
        vmls.f32 s8, s2, s5
        vmul.f32 s9, s3, s5             @ y = aw by - ax bz + ay bw + az bx
        vmls.f32 s9, s0, s6
        vmla.f32 s9, s1, s7
        vmla.f32 s9, s2, s4
        vmul.f32 s10, s3, s6            @ z = aw bz + ax by - ay bx + az bw
        vmla.f32 s10, s0, s5
        vmls.f32 s10, s1, s4
        vmla.f32 s10, s2, s7
        vmul.f32 s11, s3, s7            @ w = aw bw - ax bx - ay by - az bz
        vmls.f32 s11, s0, s4
        vmls.f32 s11, s1, s5
        vmls.f32 s11, s2, s6
        vstmia  r5, {s8-s11}
2:      tst     r4, #SHOT_MOVE
        beq     3f
        @ p = the frame (u = s0-s2, w = s3) applied to the player's local position (v = s4-s6),
        @ plus the offset: t = 2 (u x v); v' = v + w t + u x t
        add     r5, r12, #MB_SHOT_FRAME
        vldmia  r5, {s0-s3}
        add     r5, r2, #ACTOR_LOCAL_POS
        vldmia  r5, {s4-s6}
        vmul.f32 s7, s1, s6             @ tx = uy vz - uz vy
        vmls.f32 s7, s2, s5
        vmul.f32 s8, s2, s4             @ ty = uz vx - ux vz
        vmls.f32 s8, s0, s6
        vmul.f32 s9, s0, s5             @ tz = ux vy - uy vx
        vmls.f32 s9, s1, s4
        vadd.f32 s7, s7, s7
        vadd.f32 s8, s8, s8
        vadd.f32 s9, s9, s9
        vmla.f32 s4, s3, s7             @ v += w t
        vmla.f32 s5, s3, s8
        vmla.f32 s6, s3, s9
        vmla.f32 s4, s1, s9             @ v += u x t
        vmls.f32 s4, s2, s8
        vmla.f32 s5, s2, s7
        vmls.f32 s5, s0, s9
        vmla.f32 s6, s0, s8
        vmls.f32 s6, s1, s7
        add     r5, r12, #MB_SHOT_OFFSET
        vldmia  r5, {s0-s2}
        vadd.f32 s4, s4, s0
        vadd.f32 s5, s5, s1
        vadd.f32 s6, s6, s2
        ldr     r5, [sp, #SHOT_SAVED + 8]
        vstmia  r5, {s4-s6}
3:      tst     r4, #SHOT_NO_TARGET
        ldrne   r5, lit_no_target
        strne   r5, [sp, #SHOT_SAVED + 12]
        vpop    {d0-d7}
9:      pop     {r4, r5}
        ldr     pc, lit_spawn           @ 0x485638

@ ---- A passed flier: entered by `beq keep_stub` at 0x3E8C9C in place of `beq 0x3E8D00`, inside
@ the function that ends a flying enemy's scripted path (0x3E8C34), where the enemy's placement
@ has no "fly it again" flag and the game goes on to make it vanish. r4 = the path state, the
@ function's frame is pushed, r6 = 1. Younger than the mailbox's limit (seconds since the enemy
@ entered its path state; the game keeps counting across restarts): the function's own restart
@ code (0x3E8CDC); else its vanish code (0x3E8D00), as the game. Uses r12, s0, s1 and the flags
@ (both targets write s0 or call a function before reading any of them); r0-r3 are kept.
keep_stub:
        ldr     r12, lit_mailbox
        vldr    s0, [r4, #PATH_STATE_TIME]
        vldr    s1, [r12, #MB_KEEP_SECONDS]
        vcmpe.f32 s0, s1
        vmrs    APSR_nzcv, fpscr
        ldrmi   pc, lit_path_restart    @ less than the limit (not for a NaN): 0x3E8CDC
        ldr     pc, lit_path_vanish     @ 0x3E8D00

@ ---- The player's round shadow: entered by `b shadow_stub` at 0x57B054, the first instruction of
@ the function that puts an actor's round shadow on the ground for this frame (r0 = the actor's
@ movement state, the actor at [r0+0x30]; r1 = a mode; entered by `bl` from the movement
@ states, lr = their return address). For the local player's actor it returns at once, so his
@ shadow is not drawn this frame; for everyone else it runs the replaced push and goes on at
@ 0x57B058. No player in the mailbox (0): everyone's shadow, as the game. Uses r2, r12 and the
@ flags (the function writes r2 before it reads it and never reads r12; its own early exit
@ leaves r2 and the flags changed too); r0, r1, r3-r11, sp and lr are kept.
shadow_stub:
        ldr     r12, lit_mailbox
        ldr     r12, [r12, #MB_PLAYER]
        cmp     r12, #0
        beq     1f
        ldr     r2, [r0, #SHADOW_ACTOR]
        cmp     r2, r12
        bxeq    lr                      @ the player's: no shadow this frame
1:      push    {r4, r5, lr}            @ the instruction replaced at 0x57B054
        ldr     pc, lit_shadow_continue @ 0x57B058, the function's second instruction

@ ---- The scene camera's angle and shape (AzaharFrame kiuwide): entered by `b fov_stub` at
@ 0x45E04C, the first instruction of a camera node's angle setter (r0 = the node, s0 = the angle
@ the game asks for, radians; the scene camera's is set by it every game frame, land and air,
@ through each of the game's cameras). For the mailbox's node the angle and the shape become the
@ mailbox's (the game's s0 is not used, so its zooms do nothing) and, when either was not ours
@ yet, the node's dirty bits are cleared as the setter does for a new angle, so its projection
@ (and its cull planes) are built again from them. Any other node, or none in the mailbox: the
@ replaced instruction and on, as the game, with only r12 and the flags changed. On the mailbox's
@ path r1, r12 and the flags (the setter itself writes r1, s1 and the flags); s0, s1 are kept.
fov_stub:
        ldr     r12, lit_mailbox
        ldr     r12, [r12, #MB_WIDE_NODE]
        cmp     r12, r0
        bne     fov_pass
        cmp     r12, #0
        beq     fov_pass
        ldr     r12, lit_mailbox
        ldr     r1, [r12, #MB_WIDE_FOV]
        ldr     r12, [r0, #NODE_FOV]
        cmp     r12, r1                 @ the angle is ours already?
        ldr     r12, lit_mailbox
        ldr     r12, [r12, #MB_WIDE_ASPECT]
        ldreq   r1, [r0, #NODE_ASPECT]
        cmpeq   r1, r12                 @ and the shape?
        bxeq    lr                      @ both: nothing changes (as the setter with the same angle)
        str     r12, [r0, #NODE_ASPECT]
        ldr     r12, lit_mailbox
        ldr     r12, [r12, #MB_WIDE_FOV]
        str     r12, [r0, #NODE_FOV]
        ldr     r1, [r0, #NODE_FLAGS]
        bic     r1, r1, #NODE_DIRTY
        str     r1, [r0, #NODE_FLAGS]
        bx      lr
fov_pass:
        vldr    s1, [r0, #NODE_FOV]     @ the instruction replaced at 0x45E04C
        ldr     pc, lit_fov_continue    @ 0x45E050, the setter's second instruction

@ ---- A script torn down a moment before its fade in (60 FPS only): entered by `b fade_stub` at
@ 0x48C610, the first instruction of the function that clears a script runner's works (r0 = the
@ works map; called as the runner's owner goes, 0x48CCE8 and 0x475E04). The game plans a script's
@ last wait to end in the very update its owner goes in; at 60 an update is one frame, not two, the
@ owner goes with up to two updates' worth (4 frames) of the wait left, and the screen the script
@ had faded out stays so for good. So: on a wait with no more than that left and a fade in from
@ white or black next, the fade in starts now, written as the game's own (0x464278) writes it.
@ Anything else: only the replaced instruction. Free here: r1-r3, r12, s0, s1 and the flags (the
@ function takes r0 alone), r4-r6 after the push.
fade_stub:
        push    {r4, r5, r6, lr}        @ the instruction replaced at 0x48C610
        ldr     r1, [r0, #WORKS_COMMAND]
        cmp     r1, #0
        beq     9f
        ldr     r2, [r1]
        ldr     r3, lit_wait_vtable
        cmp     r2, r3
        bne     9f                      @ not on a wait
        ldr     r1, [r1, #COMMAND_NEXT]
        cmp     r1, #0
        ldrne   r1, [r1]
        cmpne   r1, #0
        beq     9f
        ldr     r2, [r1]
        ldr     r3, lit_fade_vtable
        cmp     r2, r3
        bne     9f                      @ r1 = the next command: a fade
        ldrb    r2, [r1, #FADE_IN]
        cmp     r2, #0
        beq     9f
        ldrb    r2, [r1, #FADE_KIND]
        cmp     r2, #1
        bhi     9f
        @ the wait's work in the map (r4 = the best node so far, r3 = the key)
        ldr     r3, lit_wait_key
        add     r4, r0, #4
        ldr     r2, [r0, #WORKS_ROOT]
        mov     r12, #64                @ (deeper than any map of the game)
1:      cmp     r2, #0
        beq     2f
        ldrb    r5, [r2, #NODE_REAL]
        cmp     r5, #0
        beq     2f
        subs    r12, r12, #1
        bmi     9f
        ldr     r5, [r2, #NODE_KEY]
        cmp     r5, r3
        ldrlo   r2, [r2, #NODE_RIGHT]
        movhs   r4, r2
        ldrhs   r2, [r2, #NODE_LEFT]
        b       1b
2:      add     r5, r0, #4
        cmp     r4, r5
        beq     9f
        ldr     r5, [r4, #NODE_KEY]
        cmp     r5, r3
        bne     9f
        ldr     r4, [r4]
        vldr    s0, [r4, #WORK_LEFT - 4]
        vldr    s1, lit_four
        vcmpe.f32 s0, s1
        vmrs    APSR_nzcv, fpscr
        bhi     9f                      @ more left, or a NaN
        vldr    s0, [r1, #FADE_FRAMES]
        vcmpe.f32 s0, #0
        vmrs    APSR_nzcv, fpscr
        ble     9f                      @ (a NaN goes on, as in the game)
        ldr     r2, lit_fades
        ldr     r2, [r2]
        cmp     r2, #0
        beq     9f
        ldrb    r3, [r1, #FADE_SCREEN]
        add     r2, r2, r3, lsl #2
        ldr     r2, [r2, #FADES_SCREENS]
        cmp     r2, #0
        beq     9f
        ldrb    r3, [r1, #FADE_SLOT]
        add     r3, r3, r3, lsl #3
        add     r2, r2, r3, lsl #3      @ 0x48 bytes a slot
        ldrb    r3, [r1, #FADE_KIND]
        cmp     r3, #0
        mvneq   r3, #0xFF               @ white: 0xFFFFFF00
        movne   r3, #0                  @ black
        str     r3, [r2, #SLOT_COLOUR]
        mov     r3, #0
        str     r3, [r2, #SLOT_TARGET]
        vldr    s1, lit_minus_one
        vdiv.f32 s1, s1, s0
        vstr    s1, [r2, #SLOT_SPEED]
9:      ldr     pc, lit_fade_continue   @ 0x48C614, the function's second instruction

@ ---- A dash on land without the flick: entered by `b dash_stub` at 0x61003C, right after the game
@ has decided whether the stick flicked (r4 = the pad, r5 = its held bits so far, r0 = the bits to
@ add). While the app asks and this is the local player's pad, the flick's bit goes in as if it had.
@ The game dashes the way of the lean; with none, back. Everything after is the game's own (its
@ input ring, its states, its tiredness). Free: r0-r3, r12 and the flags (after a call).
dash_stub:
        orr     r5, r5, r0              @ the instruction replaced at 0x61003C
        ldr     r1, lit_mailbox
        ldr     r2, [r1, #MB_DODGE_FLAGS]
        tst     r2, #DODGE_LAND
        beq     9f
        ldr     r2, [r1, #MB_DODGE_PAD]
        cmp     r2, r4
        bne     9f
        ldr     r0, [r4, #PAD_LEAN_X]
        ldr     r1, [r4, #PAD_LEAN_Y]
        bic     r2, r0, #0x80000000     @ how far, as bits: they order as the numbers do
        bic     r3, r1, #0x80000000
        cmp     r2, #0x3E000000         @ 0.125
        cmplo   r3, #0x3E000000
        bhs     1f
        mov     r0, #0                  @ no lean: back
        str     r0, [r4, #PAD_LEAN_X]
        mov     r0, #0x3F800000
        str     r0, [r4, #PAD_LEAN_Y]
        bic     r5, r5, #HELD_WAYS
        orr     r5, r5, #0x10
        b       2f
1:      tst     r5, #HELD_WAYS
        bne     2f
        cmp     r2, r3                  @ a lean too small for the game to call a way: its larger half
        bls     3f
        cmp     r0, #0
        orrpl   r5, r5, #0x2
        orrmi   r5, r5, #0x4
        b       2f
3:      cmp     r1, #0
        orrpl   r5, r5, #0x10
        orrmi   r5, r5, #0x8
2:      orr     r5, r5, #HELD_DASH
9:      ldr     pc, lit_dash_continue   @ 0x610040

@ ---- The air dodge without the quick reversal: entered by `b dodge_stub` at 0x4E377C, where the
@ flight's update reads the request its message handler leaves (r5 = the flight state, r4 = its
@ controller). While the app asks and it is the player's, and the game's own block has run out: a
@ request as the game makes it (2 right, 1 left), stored too, for 0x4E37A0 reads it again. Free:
@ r0-r3, r12, s0-s15 and the flags (after a call).
dodge_stub:
        ldrb    r0, [r5, #FLIGHT_REQUEST]       @ the instruction replaced at 0x4E377C
        cmp     r0, #0
        bne     9f                      @ the game's own dodge
        ldr     r1, lit_mailbox
        ldr     r2, [r1, #MB_DODGE_FLAGS]
        tst     r2, #DODGE_AIR
        beq     9f
        ldr     r2, [r1, #MB_PLAYER]
        cmp     r2, #0
        beq     9f
        ldr     r3, [r4, #FLIGHT_ACTOR]
        cmp     r2, r3
        bne     9f
        ldr     r2, [r4, #FLIGHT_BLOCK]
        cmp     r2, #0                  @ (as a number: above 0 as f32 is above 0 as an integer)
        bgt     9f
        ldr     r2, [r4, #FLIGHT_WANTED]
        bics    r3, r2, #0x80000000
        ldreq   r2, [r1, #MB_DODGE_X]   @ no lean across
        cmp     r2, #0
        movgt   r0, #2
        movle   r0, #1
        strb    r0, [r5, #FLIGHT_REQUEST]
9:      ldr     pc, lit_dodge_continue  @ 0x4E3780

@ ---- The way of an air dodge: entered by `b dodge_way_stub` at 0x4E37E4, on a dodge only, where
@ the game makes the velocity the stick asks for (s2, s1 loaded, s3 the third) a unit vector. With
@ none it divides 0 by 0 and Pit is thrown to the edge: then the app's way. Free: r0, r1, s0, s4
@ and the flags (written next).
dodge_way_stub:
        vldr    s3, [r4, #FLIGHT_WANTED + 8]    @ the instruction replaced at 0x4E37E4
        vmul.f32 s0, s2, s2
        vmla.f32 s0, s1, s1
        vmla.f32 s0, s3, s3
        vldr    s4, lit_small
        vcmpe.f32 s0, s4
        vmrs    APSR_nzcv, fpscr
        bgt     9f
        ldr     r1, lit_mailbox
        vldr    s2, [r1, #MB_DODGE_X]
        vldr    s1, [r1, #MB_DODGE_Y]
        vsub.f32 s3, s3, s3
9:      ldr     pc, lit_way_continue    @ 0x4E37E8

@ ---- A shot's muzzle flash: entered by `b flash_stub` at 0x539004, where a shooter that has just
@ fired tests the effect its weapon gives the shot (r7; none: 0 or less, and the game goes to its
@ end) before it puts it at the weapon; r6 = the shooter's actor. The player's, when the mailbox
@ says so, is none. Everything else of the shot is done by then (the bullet, the sound). Free: r0,
@ r12 (written next) and the flags, which are the replaced instruction's when it goes on.
flash_stub:
        ldr     r12, lit_mailbox
        ldr     r0, [r12, #MB_NO_FLASH]
        cmp     r0, #0
        beq     9f
        ldr     r0, [r12, #MB_PLAYER]
        cmp     r0, r6
        moveq   r7, #0
9:      cmp     r7, #0                  @ the instruction replaced at 0x539004
        ldr     pc, lit_flash_continue  @ 0x539008

@ ---- Literals (the only words that name an address) ----
lit_mailbox:        .word   MAILBOX
lit_actor_vtable:   .word   ACTOR_VTABLE
lit_sink_continue:  .word   SINK_CONTINUE
lit_spawn:          .word   SPAWN
lit_no_target:      .word   0xFFFFFE00
lit_path_restart:   .word   PATH_RESTART
lit_path_vanish:    .word   PATH_VANISH
lit_shadow_continue: .word  SHADOW_CONTINUE
lit_fov_continue:   .word   FOV_CONTINUE
lit_fade_continue:  .word   FADE_CONTINUE
lit_wait_vtable:    .word   WAIT_VTABLE
lit_fade_vtable:    .word   FADE_VTABLE
lit_wait_key:       .word   WAIT_KEY
lit_fades:          .word   FADES
lit_four:           .word   0x40800000  @ 4.0
lit_minus_one:      .word   0xBF800000  @ -1.0
lit_dash_continue:  .word   DASH_CONTINUE
lit_dodge_continue: .word   DODGE_CONTINUE
lit_way_continue:   .word   WAY_CONTINUE
lit_flash_continue: .word   FLASH_CONTINUE
lit_small:          .word   0x358637BD  @ 0.000001
image_end:
