; RetroGBm startup. Two builds, one assembly source: DMG and CGB.
; Only hardware interfaces and cartridge header fields are used. No splash,
; logo validation, jingle, cartridge RAM writes, or external firmware data.

DEF rTIMA EQU $FF05
DEF rTMA  EQU $FF06
DEF rTAC  EQU $FF07
DEF rIF   EQU $FF0F
DEF rNR11 EQU $FF11
DEF rNR12 EQU $FF12
DEF rNR50 EQU $FF24
DEF rNR51 EQU $FF25
DEF rNR52 EQU $FF26
DEF rWAVE EQU $FF30
DEF rLCDC EQU $FF40
DEF rSTAT EQU $FF41
DEF rSCY  EQU $FF42
DEF rSCX  EQU $FF43
DEF rLYC  EQU $FF45
DEF rBGP  EQU $FF47
DEF rOBP0 EQU $FF48
DEF rOBP1 EQU $FF49
DEF rWY   EQU $FF4A
DEF rWX   EQU $FF4B
DEF rKEY0 EQU $FF4C
DEF rVBK  EQU $FF4F
DEF rBANK EQU $FF50
DEF rBGPI EQU $FF68
DEF rBGPD EQU $FF69
DEF rOBPI EQU $FF6A
DEF rOBPD EQU $FF6B
DEF rOPRI EQU $FF6C
DEF rIE   EQU $FFFF

SECTION "Startup", ROM0[$0000]
Reset:
    di
    ld sp, $FFFE
    xor a
    ldh [rIE], a
    ldh [rLCDC], a            ; No visible partially initialised picture.
    ldh [rNR52], a
    ldh [rTAC], a
    ldh [rTMA], a
    ldh [rTIMA], a
    ldh [rSTAT], a
    ldh [rSCY], a
    ldh [rSCX], a
    ldh [rLYC], a
    ldh [rWY], a
    ldh [rWX], a

    ; Start with blank tiles/maps and no sprites, independently of RAM power-up.
IF DEF(CGB)
    ld a, 1
    ldh [rVBK], a
    call ClearVramBank
    xor a
    ldh [rVBK], a
ENDC
    call ClearVramBank
    ld hl, $FE00
    ld b, 160
.clearObject
    ld [hli], a
    dec b
    jr nz, .clearObject

IF DEF(CGB)
    jp ColourStartup
ELSE
    call EnableScreenAndAudio
    ld bc, $0013
    ld de, $00D8
    ld hl, $014D
    ld a, [hl]                ; This byte only selects the DMG hand-off flags.
    or a
    jr z, .flagsReady         ; F=$80 for zero, $B0 otherwise.
    ld a, $FF
    add a, 1
.flagsReady
    ld a, $01
    jp Unmap
ENDC

; Zero 32 pages of VRAM. Independent of register contents on reset; returns A=0.
ClearVramBank:
    ld hl, $8000
    ld b, 32
    xor a
.page
    ld c, 0
.byte
    ld [hli], a
    dec c
    jr nz, .byte
    dec b
    jr nz, .page
    ret

EnableScreenAndAudio:
    ld a, $FC
    ldh [rBGP], a
    ld a, $FF
    ldh [rOBP0], a
    ldh [rOBP1], a
    ld a, $80
    ldh [rNR52], a
    ldh [rNR11], a
    ld a, $F3
    ldh [rNR12], a
    ldh [rNR51], a
    ld a, $77
    ldh [rNR50], a            ; No channel trigger: startup stays silent.
    ld a, $91
    ldh [rLCDC], a
    ld a, 1
    ldh [rIF], a              ; VBlank pending; IE and IME are still clear.
    ret

SECTION "Cartridge hand-off", ROM0[$00FE]
Unmap:
    ldh [rBANK], a            ; The next opcode is fetched at cartridge $0100.
    ASSERT @ == $0100

IF DEF(CGB)
; The cartridge must remain visible at $0100-$01FF throughout the boot.
SECTION "Colour-only startup", ROM0[$0200]
ColourStartup:
    ; CH3 is off. The CGB's post-boot wave RAM alternates $00 and $FF.
    ld hl, rWAVE
    ld b, 16
    xor a
.waveByte
    ld [hli], a
    cpl
    dec b
    jr nz, .waveByte

    ld a, $80                 ; Use auto-increment while the LCD is off.
    ldh [rBGPI], a
    ldh [rOBPI], a
    ld a, $FF                 ; All eight palettes on both ports start white.
    ld b, 64
.white
    ldh [rBGPD], a
    ldh [rOBPD], a
    dec b
    jr nz, .white

    ld a, [$0143]             ; Defined header flag, outside the firmware mapping.
    bit 7, a
    jr z, .monochrome
    and $C0                   ; No undocumented PGB/test mode.
    ldh [rKEY0], a
    xor a
    ldh [rOPRI], a            ; Native CGB object priority.
    ldh [rBGPI], a
    ldh [rOBPI], a
    ld bc, $0000
    ld de, $FF56
    ld hl, $000D
    jr .ready

.monochrome
    ; Auto-increment wrapped both palette indices back to zero in .white.
    ; BG 0 + OBJ 0 and 1 are the palettes used in compatibility mode.
    ld hl, Slate
    ld b, 8
.firstRamp
    ld a, [hli]
    ldh [rBGPD], a
    ldh [rOBPD], a
    dec b
    jr nz, .firstRamp
    ld hl, Slate
    ld b, 8
.secondObjectRamp
    ld a, [hli]
    ldh [rOBPD], a
    dec b
    jr nz, .secondObjectRamp
    xor a
    ldh [rBGPI], a
    ldh [rOBPI], a
    inc a
    ldh [rOPRI], a            ; X-coordinate priority, as on a DMG.
    ld a, $04
    ldh [rKEY0], a

    ; Physical CGB register signatures differ for certain licensee/title fields.
    ; These signatures do not select our palette or control cartridge acceptance.
    call TitleSum
    ld de, $0008
    ld hl, $007C
    ld a, b
    cp $43
    jr z, .specialTitle
    cp $58
    jr nz, .ready
.specialTitle
    ld hl, $991A
.ready
    call EnableScreenAndAudio
    xor a                     ; Z=1, N/H/C=0.
    ld a, $11                 ; Physical CGB identifier in both display modes.
    jp Unmap

; Return BC=(sum of 16 title bytes, 0) for the documented licensee, else BC=0.
TitleSum:
    ld bc, 0
    ld a, [$014B]
    cp 1
    jr z, .sum
    cp $33
    ret nz
    ld a, [$0144]
    cp '0'
    ret nz
    ld a, [$0145]
    cp '1'
    ret nz
.sum
    ld hl, $0134
    ld c, 16
    xor a
.nextByte
    add a, [hl]
    inc hl
    dec c
    jr nz, .nextByte
    ld b, a
    ret

; A project-defined quiet slate ramp, light to dark. Not a title/palette table.
Slate:
    dw $7FFF, $5ED5, $356B, $0821
    ASSERT @ <= $0900
ENDC
