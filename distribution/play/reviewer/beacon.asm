; Beacon Ferry: an original, silent Game Boy review cartridge.
; No manufacturer logo, no firmware and no third-party game data.
SECTION "Entry", ROM0[$100]
    nop
    jp start
SECTION "Header", ROM0[$134]
    db "BEACON FERRY"
SECTION "Program", ROM0[$150]
start:
    di
    ld sp,$fffe
    ldh a,[$ff40]
    bit 7,a
    jr z,.off
.wait:
    ldh a,[$ff44]
    cp 144
    jr c,.wait
.off:
    xor a
    ldh [$ff40],a
    ld de,$8000
    ld hl,art
    ld bc,map-art
    call copy
    ld de,$9800
    ld hl,map
    ld bc,32*18
    call copy
    xor a
    ld hl,$fe00
    ld b,160
.clear: ld [hli],a
    dec b
    jr nz,.clear
    ld a,$e4
    ldh [$ff47],a
    ldh [$ff48],a
    ld a,36
    ld [$c000],a ; skiff X (screen X + 8)
    ld a,130
    ld [$c001],a ; skiff Y (screen Y + 16)
    ld a,90
    ld [$c002],a ; buoy X
    xor a
    ld [$c003],a ; count, alternates goals
    call drawsprites
    ld a,$93
    ldh [$ff40],a
frame:
    ldh a,[$ff44]
    cp 144
    jr c,frame
    ld a,$20
    ldh [$ff00],a
    ldh a,[$ff00]
    ldh a,[$ff00]
    cpl
    ld b,a
    ld a,[$c000]
    bit 0,b
    jr z,.left
    cp 156
    jr nc,.left
    inc a
.left:
    bit 1,b
    jr z,.ydir
    cp 10
    jr c,.ydir
    dec a
.ydir:
    ld [$c000],a
    ld a,[$c001]
    bit 2,b
    jr z,.down
    cp 117
    jr c,.down
    dec a
.down:
    bit 3,b
    jr z,.moved
    cp 151
    jr nc,.moved
    inc a
.moved:
    ld [$c001],a
    sub 126
    cp 10
    jr nc,.render
    ld a,[$c002]
    ld c,a
    ld a,[$c000]
    sub c
    add 5
    cp 11
    jr nc,.render
    ld hl,$c003
    inc [hl]
    ld a,[hl]
    rra
    ld a,32
    jr c,.goal
    ld a,136
.goal:
    ld [$c002],a
.render:
    call drawsprites
.notblank:
    ldh a,[$ff44]
    cp 144
    jr nc,.notblank
    jp frame
drawsprites:
    ld hl,$fe00
    ld a,[$c001]
    ld [hli],a
    ld a,[$c000]
    ld [hli],a
    xor a ; skiff uses first tile
    ld [hli],a
    ld [hli],a
    ld a,130
    ld [hli],a
    ld a,[$c002]
    ld [hli],a
    ld a,1 ; buoy
    ld [hli],a
    xor a
    ld [hl],a
    ret
copy:
    ld a,[hli]
    ld [de],a
    inc de
    dec bc
    ld a,b
    or c
    jr nz,copy
    ret
art:
    INCBIN "tiles.bin"
map:
    INCBIN "map.bin"
