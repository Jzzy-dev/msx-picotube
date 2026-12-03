; PicoTube - video for the MSX2 with a PicoVerse 2350 - MSX side, 1.1
; picotube.asm - 16 KB cartridge ROM (4000h-7FFFh), sjasmplus
;
;   W  the PC's screen or one of its windows, through PicoAmp for Windows
;      (the cartridge fetches it over the WiFi); the keys go to the PC
;   F  a movie from the microSD card (pictures and sound from the cartridge)
;   A  the PC's address (kept in the cartridge)
;   1  speed test: 256 KB to VRAM with OTIR and with unrolled OUTI, from the
;      cartridge window and from MSX RAM, in SCREEN 5 (display on and off)
;      and SCREEN 8; every run is read back from VRAM and checked
;   2-5 test video
; A frame is a list of rectangles (copies and HMMV fills, pico/proto.h) for
; each VRAM page: only what differs from what that page shows. The MSX takes
; the newest frame for a page that is not shown and not waiting, writes it, and the frame interrupt (H.TIMI) shows that page and sets its
; palette: no tearing, and with three pages in SCREEN 5 the next frame is
; written while one waits. Needs an MSX2.

; ---- BIOS ----
WRTVDP  equ 0047h
CHGMOD  equ 005Fh
CHGCLR  equ 0062h
CHSNS   equ 009Ch
CHGET   equ 009Fh
CHPUT   equ 00A2h
BEEP    equ 00C0h
INITXT  equ 006Ch
POSIT   equ 00C6h           ; H column, L row (from 1)
CLS     equ 00C3h
GTPAD   equ 00DBh           ; A = 12 (port 1) / 16 (port 2): read the mouse, +1 / +2: its X / Y offsets
GTTRIG  equ 00D8h           ; A = 1 / 2: port 1 / 2 button 1; 3 / 4: button 2
PATBAS  equ 0F926h          ; the sprite patterns (this screen)
ATRBAS  equ 0F928h          ; the sprite attributes (colours 200h before them)
KILBUF  equ 0156h
RSLREG  equ 0138h
ENASLT  equ 0024h
EXPTBL  equ 0FCC1h
SLTTBL  equ 0FCC5h
EXBRSA  equ 0FAF8h
RG1SAV  equ 0F3E0h
RG8SAV  equ 0FFE7h
RG9SAV  equ 0FFE8h
LINL40  equ 0F3AEh
CLIKSW  equ 0F3DBh
FORCLR  equ 0F3E9h
BAKCLR  equ 0F3EAh
BDRCLR  equ 0F3EBh
JIFFY   equ 0FC9Eh
H_TIMI  equ 0FD9Fh

; ---- VDP ----
VDP_D   equ 98h
VDP_C   equ 99h
VDP_P   equ 9Ah
VDP_I   equ 9Bh

; ---- cartridge (pico/proto.h) ----
ST_BASE   equ 7F00h
ST_SEQ    equ 7F04h
ST_TSUM   equ 7F06h
ST_TSLOT  equ 7F09h
ST_TSEQ   equ 7F0Ah
ST_NET    equ 7F0Bh
ST_COUNT  equ 7F0Ch
ST_PCSCR  equ 7F0Dh
ST_MSGSEQ equ 7F0Eh            ; + 1 when ST_MSG has news while busy (progress)
ST_KIND   equ 7F0Fh            ; F: what an entry opened: 1 a folder (its list), 2 a movie
ST_CURSOR equ 7F10h            ; the browser: the entry to start on
ST_PLAYER equ 7F11h            ; 1: a movie is chosen (ESC in the browser goes back to it)
ST_PCADDR equ 7F40h
ST_MSG    equ 7F60h
W_KEY     equ 7F80h
W_BANK    equ 7F84h
W_TAKE    equ 7F85h
W_MODE    equ 7F86h
W_HELLO   equ 7F87h
W_TEXT    equ 7F88h
W_CMD     equ 7F89h
W_ARG     equ 7F8Ah
W_DONE    equ 7F8Bh
WIN       equ 8000h
TEST_BANK equ 12
TEXT_BANK equ 13
TAB       equ 0BC00h            ; a slot's rectangles for page 0 (its bank 3); page p + p * 128
PALW      equ 0BFE0h            ; a slot's palette
R_COPY    equ 1
R_FILL    equ 2
R_RUNS    equ 3
VM_PC     equ 5
VM_PC8    equ 6
VM_BROWSE equ 7                ; the movies' browser: SCREEN 7, drawn by the cartridge
CMD_LIST  equ 1
CMD_WATCH equ 2
CMD_STOP  equ 3
CMD_LIST_SD equ 4
CMD_PLAY_SD equ 5
CMD_UP    equ 6
CMD_RELIST equ 7
CMD_PLAYER equ 8
CMD_BYE   equ 9            ; the MSX waits in RAM: restart as PicoAmp
W_FONT    equ 7F8Ch
W_CLICK   equ 7F8Dh            ; a mouse click: 0, button (1 left, 2 right), x, y

; ---- RAM (page 3) ----
SEQL    equ 0C000h      ; sequence number of the frame taken last
MODE    equ 0C001h      ; video mode 1-5
SCRN    equ 0C002h      ; 5 or 8
DPAGE   equ 0C003h      ; the page shown
SLOT    equ 0C004h
ADDR    equ 0C005h      ; 3 bytes: VRAM address being written
HZ      equ 0C008h      ; 50 or 60
BANK    equ 0C009h
ROWC    equ 0C00Ah
N128    equ 0C00Bh      ; 2 bytes
PGB     equ 0C00Dh      ; 3 bytes: VRAM address of the target page
REP     equ 0C010h
METH    equ 0C011h      ; speed test: 0 OTIR cart, 1 OUTI cart, 2 OUTI RAM
DSTR14  equ 0C012h      ; speed test: R#14 of the target (page 1)
JSTART  equ 0C013h      ; 2 bytes
EXPECT  equ 0C015h      ; 2 bytes: expected sum
RESOK   equ 0C017h      ; speed test results are there
CFG     equ 0C018h
PPAGE   equ 0C019h      ; the page to show at the next frame interrupt (FFh: none)
TPAGE   equ 0C01Ah      ; the page being written
NPAGES  equ 0C01Bh      ; 3 (SCREEN 5) or 2 (SCREEN 8)
PALON   equ 0C01Ch      ; the hook sets the palette
NEEDCE  equ 0C01Dh      ; a fill runs: wait before the next copy
RLEFT   equ 0C01Eh      ; rectangles left
CHN     equ 0C01Fh      ; blocks in this bank
A16X4   equ 0C2F0h      ; the row loop: A16 * 4
RES     equ 0C020h      ; 9 x 4: ticks (2), result (1: 0 ok, 1 error, 2 no int), -
OLDHOOK equ 0C048h      ; 5 bytes: H.TIMI as it was
LINE    equ 0C050h      ; 40 bytes: the address typed
LINELEN equ 0C07Fh
PLAYCMD equ 0C07Eh      ; W: CMD_WATCH, F: CMD_PLAY_SD
MSGSEQ  equ 0C078h      ; ST_MSGSEQ as last shown
MS_PORT equ 0C080h      ; the mouse: its port (0: none found yet)
MS_X    equ 0C081h      ;   where the pointer is
MS_Y    equ 0C082h
MS_PREV equ 0C083h      ;   the buttons as they were
MS_PROBE equ 0C084h     ;   looking for it: a count
MS_REST equ 0C085h      ;   ports that gave 0,0 (at rest)
MS_TRY  equ 0C086h
MS_DX   equ 0C087h
MS_DY   equ 0C088h
MS_FN   equ 0C089h
MS_JIF  equ 0C08Ah      ;   JIFFY when last read (once a frame)
MS_ON   equ 0C08Bh      ;   1: this screen has the pointer
WATCHNOW equ 0C08Ch     ; the browser's "The PC's screen": the menu goes on to W
RTAB    equ 0C200h      ; 122 bytes: the frame's rectangles for the page
PALB    equ 0C280h      ; 3 x 32: each page's palette (to 0C2DFh)
HMMVB   equ 0C2E0h      ; 11 bytes: an HMMV's registers
RAMCODE equ 0C300h
BUF4K   equ 0D000h

        output "PICOTUBE.ROM"
        org 4000h

        db "AB"
        dw init
        dw 0,0,0
        ds 6,0

; ---------------------------------------------------------------------
init:
        ld a,(EXBRSA)           ; no sub-ROM: an MSX1
        or a
        jp z,msx1

        ld hl,ramcode_src       ; the fast parts run from RAM
        ld de,RAMCODE
        ld bc,ramcode_len
        ldir

        call page1_slot         ; the cartridge in page 2 too (the data window)
        ld h,80h
        call ENASLT

        xor a
        ld (CLIKSW),a           ; no key click
        ld (RESOK),a
        ld a,0FFh
        ld (PPAGE),a
        ld a,50
        ld hl,RG9SAV
        bit 1,(hl)              ; 1: PAL
        jr nz,.pal
        ld a,60
.pal:   ld (HZ),a
        di                      ; the frame interrupt shows the pages
        ld hl,H_TIMI
        ld de,OLDHOOK
        ld bc,5
        ldir
        ld a,0C3h
        ld (H_TIMI),a
        ld hl,tick_hook
        ld (H_TIMI+1),hl
        ei
        xor a
        ld (WATCHNOW),a
        ld (MS_PORT),a
        ld (MS_PREV),a
        ld (MS_REST),a
        ld a,128
        ld (MS_X),a
        ld a,100
        ld (MS_Y),a
        ld a,0A5h
        ld (W_HELLO),a
        xor a
        ld (W_MODE),a
        ld hl,(0004h)           ; the MSX's own font (CGTABL) for the cartridge's player screen
        ld bc,2048
.font:  ld a,(hl)
        ld (W_FONT),a
        inc hl
        dec bc
        ld a,b
        or c
        jr nz,.font
        jp player               ; the start: the player

; ---------------------------------------------------------------------
menu:
        xor a
        ld (W_MODE),a
        ld (PALON),a            ; (no frame's palette any more)
        ld a,0FFh
        ld (PPAGE),a
        ld a,5                  ; PicoAmp's colours: white on navy (its palette below)
        ld (FORCLR),a
        ld a,14
        ld (BAKCLR),a
        ld (BDRCLR),a
        ld a,80
        ld (LINL40),a
        xor a
        call CHGMOD
        call pa_palette
        call CHGCLR
        call KILBUF
        ld hl,txt_title
        call print
        ld a,(HZ)
        ld l,a
        ld h,0
        call prnum
        ld hl,txt_hz
        call print
        ld a,(ST_BASE)
        cp 'P'
        jr nz,.nopico
        ld a,(ST_BASE+1)
        cp 'T'
        jr nz,.nopico
        ld hl,txt_pico_ok
        call print
        ld hl,ST_PCADDR
        call print
        ld hl,txt_crlf2
        jr .p
.nopico:
        ld hl,txt_pico_no
.p:     call print
        ld hl,txt_menu
        call print
        ld a,(RESOK)
        or a
        call nz,show_results
        ld a,(WATCHNOW)         ; (the browser asked for the PC's screen)
        or a
        jr z,.key
        xor a
        ld (WATCHNOW),a
        jp watch
.key:   call CHGET
        and 0DFh                ; (upper case letters)
        cp 'W'
        jp z,watch
        cp 'F'
        jp z,player
        cp 1Bh & 0DFh
        jp z,player
        cp 'A'
        jp z,address
        or 20h                  ; (digits back)
        cp '1'
        jp z,speed
        cp '2'
        jr c,.key
        cp '6'
        jr nc,.key
        sub '1'
        jp video

; ---------------------------------------------------------------------
; W: the PC's list, then the chosen one
watch:
        ld hl,txt_asking
        call print
        ld hl,ST_PCADDR
        call print
        ld hl,txt_dots
        call print
        ld a,CMD_WATCH
        ld (PLAYCMD),a
        ld a,CMD_LIST
        jp pick_list

; pick_list: command A, then the PC's list (text bank): a key picks one, PLAYCMD watches it
pick_list:
        ld (W_CMD),a
        ld a,(ST_MSGSEQ)
        ld (MSGSEQ),a
.wait:  call CHSNS
        jr z,.nokey
        call CHGET
        cp 1Bh
        jr nz,.nokey
        ld a,CMD_STOP
        ld (W_CMD),a
        jp menu
.nokey: ld a,(ST_MSGSEQ)        ; progress
        ld hl,MSGSEQ
        cp (hl)
        jr z,.st
        ld (hl),a
        ld a,13
        call CHPUT
        ld hl,ST_MSG
        call print
.st:    ld a,(ST_NET)
        cp 1
        jr z,.wait
        cp 2
        jr z,.done
        ld hl,txt_failed
        call print
        ld hl,ST_MSG
        call print
        ld hl,txt_anykey
        call print
        call CHGET
        jp menu
.done:  ld a,(ST_KIND)
        cp 2
        jr z,.go
        ld a,TEXT_BANK
        ld (W_BANK),a
        ld hl,txt_crlf2
        call print
        ld hl,WIN
        call print
        ld hl,txt_which
        call print
.key:   call CHGET
        cp 1Bh
        jp z,menu
        cp 'a'
        jr c,.up
        sub 20h
.up:    cp 'A'
        jr c,.dig
        sub 'A'-10-1
        jr .idx
.dig:   sub '1'
.idx:   ld hl,ST_COUNT
        cp (hl)
        jr c,.pick
        call BEEP
        jr .key
.pick:  ld (W_ARG),a
        ld a,(PLAYCMD)
        ld (W_CMD),a
.go:    ld a,VM_PC
        jp video

; ---------------------------------------------------------------------
; F: the player (also the start); the cartridge says which screen (ST_PCSCR)
player:
        ld a,CMD_PLAY_SD
        ld (PLAYCMD),a
        ld a,CMD_PLAYER
        ld (W_CMD),a
        ld a,(ST_PCSCR)
        cp 5
        ld a,VM_PC
        jp z,video
        ld a,VM_PC8
        jp video

; ---------------------------------------------------------------------
; A: the PC's address, typed
address:
        ld hl,txt_addr
        call print
        xor a
        ld (LINELEN),a
.key:   call CHGET
        cp 1Bh
        jp z,menu
        cp 13
        jr z,.done
        cp 8
        jr z,.bs
        cp ' '
        jr c,.key
        cp 7Fh
        jr nc,.key
        ld b,a
        ld a,(LINELEN)
        cp 39
        jr nc,.key
        ld e,a
        ld d,0
        ld hl,LINE
        add hl,de
        ld (hl),b
        inc a
        ld (LINELEN),a
        ld a,b
        call CHPUT
        jr .key
.bs:    ld a,(LINELEN)
        or a
        jr z,.key
        dec a
        ld (LINELEN),a
        ld a,8
        call CHPUT
        ld a,' '
        call CHPUT
        ld a,8
        call CHPUT
        jr .key
.done:  ld a,(LINELEN)
        or a
        jp z,menu
        ld b,a
        ld hl,LINE
.send:  ld a,(hl)
        ld (W_TEXT),a
        inc hl
        djnz .send
        xor a
        ld (W_TEXT),a
        ld b,30                 ; the cartridge writes it to its flash
.w:     halt
        djnz .w
        jp menu

; ---------------------------------------------------------------------
; Speed test
speed:
        ld hl,txt_testing
        call print
        xor a
        ld (CFG),a
.cfg:   ld a,(CFG)
        ld b,5
        cp 2
        jr nz,.s
        ld b,8
.s:     ld a,b
        ld (SCRN),a
        call CHGMOD
        call sprites_off
        ld a,(SCRN)             ; page 1: SCREEN 5 08000h, SCREEN 8 10000h
        cp 5
        ld a,2
        jr z,.d
        ld a,4
.d:     ld (DSTR14),a
        ld a,(CFG)
        cp 1
        jr nz,.on
        ld a,(RG1SAV)           ; display off
        and 0BFh
        ld b,a
        ld c,1
        call WRTVDP
.on:    xor a
        ld (METH),a
.m:     call run_test           ; HL = ticks, A = result
        push af
        push hl
        ld a,(CFG)              ; RES + (CFG*3 + METH) * 4
        ld b,a
        add a,a
        add a,b
        ld b,a
        ld a,(METH)
        add a,b
        add a,a
        add a,a
        ld e,a
        ld d,0
        ld hl,RES
        add hl,de
        pop de
        ld (hl),e
        inc hl
        ld (hl),d
        inc hl
        pop af
        ld (hl),a
        ld hl,METH
        inc (hl)
        ld a,(hl)
        cp 3
        jr c,.m
        ld a,(RG1SAV)           ; display on again
        or 40h
        ld b,a
        ld c,1
        call WRTVDP
        ld hl,CFG
        inc (hl)
        ld a,(hl)
        cp 3
        jr c,.cfg
        ld a,1
        ld (RESOK),a
        jp menu

show_results:
        ld hl,txt_res_head
        call print
        xor a
        ld (CFG),a
.c:     xor a
        ld (METH),a
.m:     ld a,(CFG)
        ld hl,txt_cfg
        call pick
        call print
        ld a,(METH)
        ld hl,txt_meth
        call pick
        call print
        ld a,(CFG)
        ld b,a
        add a,a
        add a,b
        ld b,a
        ld a,(METH)
        add a,b
        add a,a
        add a,a
        ld e,a
        ld d,0
        ld hl,RES
        add hl,de
        ld e,(hl)
        inc hl
        ld d,(hl)               ; DE = ticks for 256 KB
        inc hl
        ld a,(hl)
        cp 2
        jr z,.noint
        push af
        push de
        ld a,(HZ)               ; KB/s = 256 * Hz / ticks
        ld h,a
        ld l,0
        call div16
        call prnum
        ld hl,txt_kbs
        call print
        pop de                  ; bytes per frame = 4 * (65535 / ticks)
        ld hl,65535
        call div16
        add hl,hl
        add hl,hl
        call prnum
        ld hl,txt_bpf
        call print
        pop af
        ld hl,txt_ok
        or a
        jr z,.pr
        ld hl,txt_err
        jr .pr
.noint: ld hl,txt_noint
.pr:    call print
        ld hl,METH
        inc (hl)
        ld a,(hl)
        cp 3
        jr c,.m
        ld hl,CFG
        inc (hl)
        ld a,(hl)
        cp 3
        jp c,.c
        ret

; HL = A-th of the 0-terminated strings at HL
pick:   or a
        ret z
        ld b,a
.n:     ld a,(hl)
        inc hl
        or a
        jr nz,.n
        djnz .n
        ret

; ---------------------------------------------------------------------
; Video: A = mode 1-6 (5, 6: the PC's screen in SCREEN 5 / 8; W_CMD has
; started it)
video:
        ld (MODE),a
        ld b,5
        cp 3
        jr c,.s5
        cp VM_PC
        jr z,.s5
        ld b,7
        cp VM_BROWSE
        jr z,.s5
        ld b,8
.s5:    ld a,b
        ld (SCRN),a
        call CHGMOD
        call sprites_off
        call KILBUF
        ld a,(SCRN)             ; pages: SCREEN 5 three, SCREEN 8 two
        cp 5
        ld a,3
        jr z,.np
        ld a,2
.np:    ld (NPAGES),a
        call clear_pages
        di
        xor a
        ld (DPAGE),a
        ld (TPAGE),a
        ld a,0FFh
        ld (PPAGE),a
        ld a,(SCRN)             ; the palette (SCREEN 5 and 7) from the frames
        cp 8
        ld a,0
        jr z,.po
        inc a
.po:    ld (PALON),a
        ei
        call ms_setup
        ld a,(MODE)
        ld (W_MODE),a
        ld a,(ST_SEQ)
        ld (SEQL),a

.loop:  call mouse
        call CHSNS
        jr z,.frame
        call CHGET
        cp 1Bh
        jr nz,.notesc
        ld a,(MS_ON)            ; the player, the browser, the help: ESC is theirs
        or a
        ld a,1Bh
        jr z,.exit
.notesc:
        ld b,a
        ld a,(MODE)
        cp VM_PC
        ld a,b
        jr nc,.other            ; the PC's screen, the player, the browser: every key to the cartridge
        cp '2'
        jr c,.other
        cp '6'
        jr nc,.other
        sub '1'
        ld hl,MODE
        cp (hl)
        jr z,.loop
        jp video
.other: ld (W_KEY),a
        jr .loop
.exit:  ld a,0FFh
        ld (PPAGE),a
        xor a
        ld (W_MODE),a
        ld a,(MODE)
        cp VM_PC
        jp c,menu

        ld a,CMD_STOP
        ld (W_CMD),a
        jp menu

.frame: ld a,(MODE)            ; the PC's screen, the player: in the screen the cartridge says
        cp VM_PC
        jr c,.nopc
        ld a,(ST_PCSCR)
        cp 0FFh                 ; (the help's T, the X box: the menu)
        jr z,.exit
        cp 0FDh                 ; (A: PicoAmp, the one firmware for both)
        jr nz,.noamp
        ld a,CMD_BYE            ; (from RAM on: the cartridge restarts)
        ld (W_CMD),a
        jp amp_reset
.noamp: cp 0FEh                 ; (the browser's "The PC's screen": the menu's W)
        jr nz,.nowat
        ld a,1
        ld (WATCHNOW),a
        jp .exit
.nowat:
        ld b,VM_BROWSE
        cp 7
        jr z,.want
        ld b,VM_PC8
        cp 8
        jr z,.want
        ld b,VM_PC
        cp 5
        jr nz,.nopc
.want:  ld a,(MODE)
        cp b
        jr z,.nopc
        ld a,b
        jp video
.nopc:  ld a,(ST_SEQ)
        ld hl,SEQL
        cp (hl)
        jr z,.idle
        call pick_page          ; a page that is not shown and not waiting
        jr c,.idle
        ld a,(TPAGE)
        ld (W_TAKE),a           ; take the newest frame, for that page
        ld a,(ST_TSLOT)
        cp 3
        jp nc,.loop
        ld (SLOT),a
        ld a,(ST_TSEQ)
        ld (SEQL),a
        call xfer
        ld (W_DONE),a           ; (the cartridge times the copies)
        jp c,.loop              ; (a frame of another mode)
        di
        ld a,(TPAGE)
        ld (PPAGE),a            ; shown at the next frame interrupt
        ei
        jp .loop
; nothing new: wait for the frame interrupt (HALT) instead of asking the
; cartridge again and again. A loop of cartridge reads every few hundred
; microseconds is a tone of a few kHz on the bus, which some MSXes let into
; their sound (a high "cricket"); now the bus is quiet until the next frame.
.idle:  halt
        jp .loop

; TPAGE = the next page after the last one written that is neither shown
; nor waiting; CF: none (SCREEN 8 with one waiting)
pick_page:
        ld a,(NPAGES)
        ld c,a
        ld b,a
        di
        ld a,(TPAGE)
.n:     inc a
        cp c
        jr c,.in
        xor a
.in:    ld hl,DPAGE
        cp (hl)
        jr z,.no
        ld hl,PPAGE
        cp (hl)
        jr z,.no
        ld (TPAGE),a
        ei
        or a
        ret
.no:    djnz .n
        ei
        scf
        ret

; clear the pages (HMMV 256 x NPAGES*256, colour 0)
clear_pages:
        ld hl,hmmv_clear
        ld de,HMMVB
        ld bc,11
        ldir
        ld a,(NPAGES)
        ld (HMMVB+7),a
        ld a,(SCRN)             ; (SCREEN 7: 512 pixels wide)
        cp 7
        jr nz,.w
        ld a,2
        ld (HMMVB+5),a
.w:     call wait_ce
        di
        ld a,36
        out (VDP_C),a
        ld a,80h+17
        out (VDP_C),a
        ld hl,HMMVB
        ld bc,11*256+VDP_I
        otir
        ei
        jp wait_ce

sprites_off:
        ld a,(RG8SAV)
        or 2
        ld b,a
        ld c,8
        jp WRTVDP

; pa_palette: PicoAmp's 16 colours (after a test or the PC's screen, whose
; palettes stay in the VDP otherwise)
pa_palette:
        di
        xor a
        out (VDP_C),a
        ld a,80h+16
        out (VDP_C),a
        ld hl,pa_pal
        ld bc,32*256+VDP_P
        otir
        ei
        ret
pa_pal: db 00h,00h, 00h,00h, 13h,01h, 26h,02h, 37h,06h, 77h,07h, 45h,04h, 01h,04h
        db 22h,07h, 71h,07h, 70h,04h, 71h,01h, 66h,02h, 23h,02h, 02h,00h, 56h,05h

; ---------------------------------------------------------------------
; The mouse (PicoAmp's way): either port, found when it first moves; an arrow
; of two sprites; a click goes to the cartridge with where it was (W_CLICK).
; Only in the player's screens (PLAYCMD = CMD_PLAY_SD, MODE >= VM_PC).

; ms_setup (after video's CHGMOD): MS_ON, the patterns and colours, hidden
ms_setup:
        xor a
        ld (MS_ON),a
        ld a,(MODE)
        cp VM_PC
        ret c
        ld a,(PLAYCMD)
        cp CMD_PLAY_SD
        ret nz
        ld a,1
        ld (MS_ON),a
        ld a,(RG1SAV)           ; 8 x 8, not magnified
        and 0FCh
        ld b,a
        ld c,1
        call WRTVDP
        ld de,(PATBAS)          ; the two patterns (0, 1)
        call ms_addr
        ld hl,ms_pat
        ld b,16
.p:     ld a,(hl)
        out (VDP_D),a
        inc hl
        djnz .p
        ei
        ld hl,(ATRBAS)          ; the colours: 16 lines each (SCREEN 7: PicoAmp's white 5, black 1)
        ld de,-200h
        add hl,de
        ex de,hl
        call ms_addr
        ld a,(SCRN)
        cp 7
        ld c,5
        jr z,.c
        ld c,15
.c:     ld b,8
.c0:    ld a,c
        out (VDP_D),a
        djnz .c0
        ld b,8
        xor a
.c0b:   out (VDP_D),a
        djnz .c0b
        ld b,8
        ld a,1
.c1:    out (VDP_D),a
        djnz .c1
        ld b,8
        xor a
.c1b:   out (VDP_D),a
        djnz .c1b
        ei
        call ms_hide
        ld a,(MS_PORT)          ; a mouse found already: shown
        or a
        call nz,ms_sprite
        ld a,(RG8SAV)           ; sprites on (sprites_off turned them off)
        and 0FDh
        ld b,a
        ld c,8
        jp WRTVDP

; DE = a VRAM address below 10000h: write there, interrupts off
ms_addr:
        ld a,d
        rlca
        rlca
        and 3
        jp set_waddr_di

; no sprites (the first's Y 216: none from it on)
ms_hide:
        ld de,(ATRBAS)
        call ms_addr
        ld a,216
        out (VDP_D),a
        ei
        ret

; the pointer at MS_X, MS_Y: sprites 0 (white) and 1 (black, behind), then the end
ms_sprite:
        ld de,(ATRBAS)
        call ms_addr
        ld a,(MS_Y)
        dec a
        ld b,a
        ld a,(MS_X)
        ld c,a
        ld a,b
        out (VDP_D),a
        ld a,c
        out (VDP_D),a
        xor a
        out (VDP_D),a           ; pattern 0
        out (VDP_D),a
        ld a,b
        out (VDP_D),a
        ld a,c
        out (VDP_D),a
        ld a,1
        out (VDP_D),a           ; pattern 1
        xor a
        out (VDP_D),a
        ld a,216
        out (VDP_D),a
        ei
        ret

ms_pat: db 000h,040h,060h,070h,078h,07Ch,060h,000h          ; white: the inside
        db 0C0h,0E0h,0F0h,0F8h,0FCh,0FEh,0FEh,0F0h          ; black: its edge

mouse:  ld a,(MS_ON)
        or a
        ret z
        ld a,(JIFFY)            ; once a frame
        ld hl,MS_JIF
        cp (hl)
        ret z
        ld (hl),a
        ld a,(MS_PORT)
        or a
        jr nz,.read
        ld a,(MS_PROBE)         ; not found yet: look every 8th frame
        inc a
        ld (MS_PROBE),a
        and 7
        ret nz
        ld a,1
        call ms_probe1
        jr nz,.found
        ld a,2
        call ms_probe1
        ret z
.found: ld (MS_PORT),a
        jr .move
.read:  call ms_read
        jr z,.btn               ; (still: the buttons only)
.move:  ld a,(MS_DX)            ; + is right / down
        call sext
        ld a,(MS_X)
        ld l,a
        ld h,0
        add hl,de
        bit 7,h
        jr z,.x1
        ld hl,0
.x1:    ld a,h
        or a
        jr z,.x2
        ld l,255
.x2:    ld a,l
        ld (MS_X),a
        ld a,(MS_DY)
        call sext
        ld a,(MS_Y)
        ld l,a
        ld h,0
        add hl,de
        bit 7,h
        jr z,.y1
        ld hl,0
.y1:    ld a,h
        or a
        jr nz,.yc
        ld a,l
        cp 211
        jr c,.y2
.yc:    ld l,210
.y2:    ld a,l
        ld (MS_Y),a
        call ms_sprite
.btn:   ld a,(MS_PORT)          ; the buttons
        call GTTRIG
        and 1
        ld b,a
        push bc
        ld a,(MS_PORT)
        add a,2
        call GTTRIG
        pop bc
        and 2
        or b
        ld b,a
        ld a,(MS_PREV)
        cpl
        and b                   ; just pressed
        ld c,a
        ld a,b
        ld (MS_PREV),a
        ld a,c
        and 3
        ret z
        ld b,1
        bit 0,c
        jr nz,.cl
        inc b
.cl:    xor a                   ; 0, the button, x, y
        ld (W_CLICK),a
        ld a,b
        ld (W_CLICK),a
        ld a,(MS_X)
        ld (W_CLICK),a
        ld a,(MS_Y)
        ld (W_CLICK),a
        ret

; ms_probe1: A = port; ZF=0 (A = port) when a mouse is there: an empty port
; (or a joystick) gives the same non-zero offsets every time, a mouse 0,0 at
; rest. So first a rest, then a movement.
ms_probe1:
        ld (MS_TRY),a
        call ms_read
        ld a,(MS_TRY)
        ld hl,MS_REST
        jr nz,.moved
        ld a,(MS_DX)            ; 0,0: a mouse at rest (or FF,FF: nothing)
        ld b,a
        ld a,(MS_DY)
        or b
        jr nz,.none
        ld a,(MS_TRY)
        or (hl)
        ld (hl),a               ; this port has rested
        xor a
        ret
.moved: and (hl)                ; moved, after a rest?
        ret z
        ld a,(MS_TRY)
        or a
        ret
.none:  xor a
        ret

; ms_read: A = port -> MS_DX, MS_DY; ZF=1 when nothing moved (or no mouse)
ms_read:
        cp 1
        ld a,12
        jr z,.p
        ld a,16
.p:     ld (MS_FN),a
        call GTPAD
        ld a,(MS_FN)
        inc a
        call GTPAD
        ld (MS_DX),a
        ld a,(MS_FN)
        add a,2
        call GTPAD
        ld (MS_DY),a
        ld c,a
        ld a,(MS_DX)
        ld b,a
        and c
        inc a
        ret z                   ; FF, FF: nothing in the port
        ld a,b
        or c
        ret

sext:   ld e,a                  ; DE = A, signed
        add a,a
        sbc a,a
        ld d,a
        ret

; wait until the VDP command engine is free (S#2 bit 0)
wait_ce:
        di
        ld a,2
        out (VDP_C),a
        ld a,80h+15
        out (VDP_C),a
.w:     in a,(VDP_C)
        rrca
        jr c,.w
        xor a
        out (VDP_C),a
        ld a,80h+15
        out (VDP_C),a
        ei
        ret

; ---------------------------------------------------------------------
; A = slot ID of page 1 (this ROM)
page1_slot:
        call RSLREG
        rrca
        rrca
        and 3
        ld e,a
        ld d,0
        ld hl,EXPTBL
        add hl,de
        ld a,(hl)
        and 80h
        jr z,.primary
        ld hl,SLTTBL
        add hl,de
        ld a,(hl)
        and 0Ch                 ; sub-slot of page 1
        or e
        or 80h
        ret
.primary:
        ld a,e
        ret

; ---------------------------------------------------------------------
print:  ld a,(hl)
        or a
        ret z
        call CHPUT
        inc hl
        jr print

; HL as a 5-wide number
prnum:  ld b,0                  ; B: a digit was printed
        ld de,10000
        call .dig
        ld de,1000
        call .dig
        ld de,100
        call .dig
        ld de,10
        call .dig
        ld a,l
        add a,'0'
        jp CHPUT
.dig:   ld a,'0'-1
.l:     inc a
        or a
        sbc hl,de
        jr nc,.l
        add hl,de
        cp '0'
        jr nz,.pr
        bit 0,b
        jr nz,.pr
        ld a,' '
        jp CHPUT
.pr:    ld b,1
        jp CHPUT

; HL = HL / DE (DE > 0, < 32768)
div16:  ld bc,0
        ld a,16
.l:     add hl,hl
        rl c
        rl b
        push hl
        ld h,b
        ld l,c
        or a
        sbc hl,de
        jr c,.no
        ld b,h
        ld c,l
        pop hl
        inc l
        jr .n
.no:    pop hl
.n:     dec a
        jr nz,.l
        ret

; ---------------------------------------------------------------------
msx1:
        call INITXT
        ld hl,txt_msx1
        call print
.stop:  jr .stop

txt_msx1:
        db "PicoTube needs an MSX2.",0
txt_title:
        db "PicoTube 1.12 - video for the MSX2 with the PicoVerse 2350",13,10
        db "Frame interrupt: ",0
txt_hz: db " Hz.  ",0
txt_pico_ok:
        db "Cartridge: PicoTube firmware answers.",13,10
        db "The PC (PicoAmp for Windows): ",0
txt_pico_no:
        db "Cartridge: NO ANSWER from the PicoTube firmware!",13,10,13,10,0
txt_crlf2:
        db 13,10,13,10,0
txt_menu:
        db " F  The player (or ESC; there ? is the help: the keys and the mouse)",13,10
        db " W  Watch the PC: its screen or a window (PicoAmp for Windows, K on)",13,10
        db "    (watching: SPACE pause, left/right seek, up/down volume, N/P, M SCREEN 5 /",13,10
        db "    large / SCREEN 8, Z whole / moving part, B/D lighter / darker, S still, ESC)",13,10
        db " A  The PC's address",13,10
        db " 1  Speed test (about 25 seconds, the screen goes dark for a while)",13,10
        db " 2  Test video: SCREEN 5, full screen 256x212, 16 colours",13,10
        db " 3  Test video: SCREEN 5, window 128x106",13,10
        db " 4  Test video: SCREEN 8, window 128x106, 256 colours",13,10
        db " 5  Test video: SCREEN 8, full screen 256x212",13,10,0
txt_asking:
        db 13,10,"Asking the PC at ",0
txt_dots:
        db " ... (ESC: back)",0
txt_failed:
        db 13,10,13,10,"That did not work: ",0
txt_anykey:
        db 13,10,"Press a key.",0
txt_which:
        db 13,10,"Which one? (ESC: back) ",0
txt_addr:
        db 13,10,"The PC's address, as PicoAmp for Windows shows it under K",13,10
        db "(like 192.168.1.20), then RETURN: ",0
txt_testing:
        db 13,10,"Testing...",0
txt_res_head:
        db 13,10,"256 KB to VRAM page 1, each run read back and checked:",13,10,0
txt_cfg:
        db " SCREEN 5         ",0
        db " SCREEN 5 dark    ",0
        db " SCREEN 8         ",0
txt_meth:
        db "OTIR from cartridge ",0
        db "OUTI from cartridge ",0
        db "OUTI from MSX RAM   ",0
txt_kbs:
        db " KB/s ",0
txt_bpf:
        db " bytes/frame  ",0
txt_ok: db "OK",13,10,0
txt_err:
        db "WRONG DATA",13,10,0
txt_noint:
        db "   no frame interrupt",13,10,0
hmmv_clear:
        db 0,0, 0,0, 0,1, 0,3, 0, 0, 0C0h

; =====================================================================
; Copied to RAM at C130h: everything that runs while bytes go to the VDP
; (an OTIR repeats by fetching its own opcode, and opcodes from the
; cartridge cost the Pico's wait states), and the frame interrupt's hook.
ramcode_src:
        DISP RAMCODE

; 128 x OUTI: (HL) to port C; enter at outi128_end - 2*n for n bytes
outi128:
        rept 128
        outi
        endr
outi128_end:
        ret

; DE = VRAM address A13-A0 in D(5-0):E, A = A16-A14; write (set_waddr) / read
set_waddr:
        call set_waddr_di
        ei
        ret
; the same, interrupts left off (the caller turns them on after its bytes)
set_waddr_di:
        di
        out (VDP_C),a
        ld a,80h+14
        out (VDP_C),a
        ld a,e
        out (VDP_C),a
        ld a,d
        and 3Fh
        or 40h
        out (VDP_C),a
        ret
set_raddr:
        di
        out (VDP_C),a
        ld a,80h+14
        out (VDP_C),a
        ld a,e
        out (VDP_C),a
        ld a,d
        and 3Fh
        out (VDP_C),a
        ei
        ret

; ADDR (24 bits) -> A = A16-A14, D = A15-A8, E = A7-A0
addr_regs:
        ld de,(ADDR)
        ld a,(ADDR+2)
        add a,a
        add a,a
        ld b,a
        ld a,d
        rlca
        rlca
        and 3
        or b
        ret

; ADDR += DE
add_addr:
        push hl
        ld hl,(ADDR)
        add hl,de
        ld (ADDR),hl
        ld a,(ADDR+2)
        adc a,0
        ld (ADDR+2),a
        pop hl
        ret

; ---- speed test: one run (METH, DSTR14); HL = ticks, A = 0 ok, 1 wrong, 2 no int
run_test:
        ld a,TEST_BANK
        ld (W_BANK),a
        ld hl,(ST_TSUM)
        ld (EXPECT),hl
        ld a,(METH)
        cp 2
        jr nz,.nocopy
        ld hl,WIN               ; 4 KB of the test bank to RAM
        ld de,BUF4K
        ld bc,1000h
        ldir
        ld hl,BUF4K             ; expected: 4 x their sum
        ld de,0
        ld bc,1000h
.sum:   ld a,(hl)
        add a,e
        ld e,a
        jr nc,.sn
        inc d
.sn:    inc hl
        dec bc
        ld a,b
        or c
        jr nz,.sum
        ex de,hl
        add hl,hl
        add hl,hl
        ld (EXPECT),hl
.nocopy:
        call wait_tick
        jr nc,.int
        ld hl,0
        ld a,2
        ret
.int:   ld hl,(JIFFY)
        ld (JSTART),hl
        ld a,16
        ld (REP),a
.rep:   ld a,(DSTR14)
        ld de,0
        call set_waddr
        ld c,VDP_D
        ld a,(METH)
        or a
        jr z,.otir
        dec a
        jr z,.outi
        ld e,4                  ; OUTI from RAM: 4 x 4 KB
.r0:    ld hl,BUF4K
        ld d,32
.r1:    call outi128
        dec d
        jr nz,.r1
        dec e
        jr nz,.r0
        jr .done
.otir:  ld hl,WIN
        ld d,64
.o1:    ld b,0
        otir
        dec d
        jr nz,.o1
        jr .done
.outi:  ld hl,WIN
        ld d,128
.u1:    call outi128
        dec d
        jr nz,.u1
.done:  ld hl,REP
        dec (hl)
        jr nz,.rep
        ld hl,(JIFFY)
        ld de,(JSTART)
        or a
        sbc hl,de
        push hl
        ld a,(DSTR14)           ; read the 16 KB back and add them up
        ld de,0
        call set_raddr
        di
        ld hl,0
        ld bc,16384
.rb:    in a,(VDP_D)
        add a,l
        ld l,a
        jr nc,.rn
        inc h
.rn:    dec bc
        ld a,b
        or c
        jr nz,.rb
        ei
        ld de,(EXPECT)
        or a
        sbc hl,de
        ld a,0
        jr z,.ok
        inc a
.ok:    pop hl
        ret

; wait for the next frame interrupt (JIFFY changes); CF: none came
wait_tick:
        ld a,(JIFFY)
        ld e,a
        ld bc,0
.w:     ld a,(JIFFY)
        cp e
        jr nz,.got
        dec bc
        ld a,b
        or c
        jr nz,.w
        scf
        ret
.got:   or a
        ret

; ---- the frame interrupt (H.TIMI, from the BIOS's interrupt; A = S#0):
; show the page that waits (R#2) and set its palette
tick_hook:
        push af
        ld a,(PPAGE)
        cp 0FFh
        jr z,.done
        ld (DPAGE),a
        ld b,a
        rrca
        rrca
        rrca                    ; page * 32
        ld c,a
        or 1Fh
        out (VDP_C),a
        ld a,80h+2
        out (VDP_C),a
        ld a,(PALON)
        or a
        jr z,.np
        xor a
        out (VDP_C),a
        ld a,80h+16
        out (VDP_C),a
        ld l,c                  ; PALB + page * 32
        ld h,0
        ld de,PALB
        add hl,de
        ld bc,32*256+VDP_P
        otir
.np:    ld a,0FFh
        ld (PPAGE),a
.done:  pop af
        jp OLDHOOK

; ---- video: write the taken frame (SLOT) to page TPAGE; CF: not this mode's
xfer:
        ld a,(SLOT)             ; the slot's bank 3: its rectangles and palette
        add a,a
        add a,a
        ld (BANK),a
        add a,3
        ld (W_BANK),a
        ld a,(TPAGE)            ; this page's list: TAB + page * 128
        rrca
        ld b,a
        and 80h
        ld l,a
        ld a,b
        and 1
        add a,high TAB
        ld h,a
        push hl
        inc hl
        ld a,(hl)               ; drawn for this mode? (bits 7-4)
        rrca
        rrca
        rrca
        rrca
        and 0Fh
        ld hl,MODE
        cp (hl)
        pop hl
        scf
        ret nz
        ld a,(hl)               ; 2 + count * 8 bytes of it
        add a,a
        add a,a
        add a,a
        add a,2
        ld c,a
        ld b,0
        ld de,RTAB
        ldir
        ld a,(TPAGE)            ; its palette, for the frame interrupt
        rrca
        rrca
        rrca
        ld e,a
        ld d,0
        ld hl,PALB
        add hl,de
        ex de,hl
        ld hl,PALW
        ld bc,32
        ldir
        ld hl,0                 ; PGB: the page's VRAM address
        ld (PGB),hl
        ld a,(TPAGE)
        ld b,a
        ld a,(SCRN)
        cp 5
        ld a,b
        jr nz,.s8
        rrca                    ; SCREEN 5: page * 8000h
        ld b,a
        and 80h
        ld (PGB+1),a
        ld a,b
        and 1
        ld (PGB+2),a
        jr .pg
.s8:    ld (PGB+2),a            ; SCREEN 8: page * 10000h
.pg:    xor a
        ld (NEEDCE),a
        ld a,(RTAB)
        or a
        ret z                   ; (NC)
        ld (RLEFT),a
        ld ix,RTAB+2
.rect:  ld a,(ix+0)
        and 3                   ; (bits 7-2: the data's offset)
        cp R_FILL
        jp z,.fill
        cp R_COPY
        jr z,.copy
        cp R_RUNS
        jp nz,.nextr
.copy:
        ld a,(NEEDCE)           ; a fill first: wait for it
        or a
        call nz,wait_ce_ram
        xor a
        ld (NEEDCE),a
        ld hl,(PGB)             ; ADDR = page + the rectangle's address
        ld e,(ix+2)
        ld d,(ix+3)
        add hl,de
        ld (ADDR),hl
        ld a,(PGB+2)
        adc a,(ix+4)
        ld (ADDR+2),a
        ld a,(ix+1)             ; data / 256: bank (bits 7-6), place in it
        ld b,a
        rlca
        rlca
        and 3
        ld c,a
        ld a,(SLOT)
        add a,a
        add a,a
        or c
        ld (BANK),a
        ld (W_BANK),a
        ld a,b
        and 3Fh
        or 80h
        ld h,a
        ld a,(ix+0)
        and 0FCh
        ld l,a
        ld c,VDP_D
        ld a,(ix+0)
        and 3
        cp R_RUNS
        jp z,.runs
        bit 7,(ix+7)
        jr z,.rows
        ; full lines: one block of wb * rows bytes, as 128-byte pieces
        ld e,(ix+6)
        ld d,0
        ld a,(ix+5)
        or a
        jr nz,.w128
        sla e                   ; 256 a row: 2 pieces
        rl d
.w128:  ld (N128),de
.chunk: ld de,(N128)
        ld a,d
        or e
        jp z,.nextr
        ld a,0C0h               ; pieces left in this bank
        sub h
        add a,a
        bit 7,l
        jr z,.l0
        dec a
.l0:    ld b,a
        ld a,d
        or a
        jr nz,.big
        ld a,e
        cp b
        jr c,.n
.big:   ld a,b
.n:     ld (CHN),a
        push hl
        call addr_regs
        call set_waddr_di       ; (the pieces after one address: no register write in between)
        pop hl
        ld a,(CHN)
        ld d,a
.c1:    call outi128
        dec d
        jr nz,.c1
        ei
        ld a,(CHN)              ; N128 -= n, ADDR += n * 128
        ld e,a
        ld d,0
        push hl
        ld hl,(N128)
        or a
        sbc hl,de
        ld (N128),hl
        ex de,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        add hl,hl
        ex de,hl
        call add_addr
        pop hl
        ld a,h
        cp 0C0h
        call z,next_bank
        jr .chunk

        ; rows narrower than the screen: one address per row, kept in
        ; registers (DE = A15-A0, A16X4 = A16 * 4)
.rows:  ld e,(ix+5)             ; entry = outi128_end - 2 * wb
        ld d,0
        push hl
        ld hl,outi128_end
        or a
        sbc hl,de
        or a
        sbc hl,de
        ld (.rcall+1),hl
        pop hl
        ld e,0                  ; the step: bytes a VRAM line (into the adds below)
        ld a,(ix+7)
        and 7Fh
        ld d,a
        srl d
        rr e
        ld a,e
        ld (.slo+1),a
        ld a,d
        ld (.shi+1),a
        ld a,(ix+6)
        ld (ROWC),a
        ld a,(ADDR+2)
        add a,a
        add a,a
        ld (A16X4),a
        ld de,(ADDR)
.r1:    ld a,d                  ; R#14 = A16-A14
        rlca
        rlca
        and 3
        ld b,a
        ld a,(A16X4)
        or b
        di
        out (VDP_C),a
        ld a,80h+14
        out (VDP_C),a
        ld a,e
        out (VDP_C),a
        ld a,d
        and 3Fh
        or 40h
        out (VDP_C),a
.rcall: call outi128
        ei                      ; (after the row: the frame interrupt's page flip writes R#2)
        ld a,e                  ; the next line
.slo:   add a,0
        ld e,a
        ld a,d
.shi:   adc a,0
        ld d,a
        jr nc,.nc
        ld a,(A16X4)
        add a,4
        ld (A16X4),a
.nc:    ld a,h
        cp 0C0h
        call z,next_bank
        ld a,(ROWC)
        dec a
        ld (ROWC),a
        jr nz,.r1
        jp .nextr

        ; runs: [the VDP's address: 4 bytes for port 99h] [the entry into
        ; the OUTIs for the length: lo, hi] [the bytes] ...; FFh: on in the
        ; next bank; FEh: the end
.runs:  ld a,(hl)
        cp 0FEh
        jp z,.nextr
        jr c,.run
        call next_bank
        jr .runs
.run:   ld c,VDP_C
        di                      ; (no page flip in between: a register write moves the VDP's address)
        outi
        outi
        outi
        outi
        ld c,VDP_D
        ld e,(hl)               ; the entry (the cartridge worked it out)
        inc hl
        ld d,(hl)
        inc hl
        ld (.rncall+1),de
.rncall:
        call outi128
        ei
        jr .runs

        ; a fill: HMMV x2*2, y + page*256, w2*2 (0: 256), h, colour
.fill:  call wait_ce_ram
        di
        ld a,36
        out (VDP_C),a
        ld a,80h+17
        out (VDP_C),a
        ld c,VDP_I
        ld a,(ix+2)
        add a,a
        out (c),a               ; DX
        ld a,0
        adc a,0
        out (c),a
        ld a,(ix+3)
        out (c),a               ; DY
        ld a,(TPAGE)
        out (c),a
        ld a,(ix+4)
        add a,a
        out (c),a               ; NX (width / 2 = 0 or 128: 256)
        ld a,(ix+4)
        or a
        jr z,.nx1
        and 80h
        jr z,.nx0
.nx1:   ld a,1
        jr .nxo
.nx0:   xor a
.nxo:   out (c),a
        ld a,(ix+5)
        out (c),a               ; NY
        xor a
        out (c),a
        ld a,(ix+1)
        out (c),a               ; CLR
        xor a
        out (c),a               ; ARG
        ld a,0C0h
        out (c),a               ; HMMV
        ei
        ld a,1
        ld (NEEDCE),a

.nextr: ld de,8
        add ix,de
        ld a,(RLEFT)
        dec a
        ld (RLEFT),a
        jp nz,.rect
        or a                    ; NC
        ret

; the next bank of the slot in the window, HL back to its start
next_bank:
        ld a,(BANK)
        inc a
        ld (BANK),a
        ld (W_BANK),a
        ld hl,WIN
        ret

; wait until the VDP command engine is free (S#2 bit 0), from RAM
wait_ce_ram:
        di
        ld a,2
        out (VDP_C),a
        ld a,80h+15
        out (VDP_C),a
.w:     in a,(VDP_C)
        rrca
        jr c,.w
        xor a
        out (VDP_C),a
        ld a,80h+15
        out (VDP_C),a
        ei
        ret

; PicoAmp again (the one firmware for both, the player's A): the cartridge
; restarts as PicoAmp, so wait here in RAM (the picture off) for about 2 s
; (3.58 MHz; the cartridge may hold /WAIT meanwhile), then the MSX's reset
amp_reset:
        di
        ld a,(RG1SAV)
        and 0BFh
        out (VDP_C),a
        ld a,80h+1
        out (VDP_C),a
        ld d,5
.o:     ld bc,0
.i:     dec bc                  ; 26 T: 65536 x = 0.48 s
        ld a,b
        or c
        jr nz,.i
        dec d
        jr nz,.o
        jp 0

        ENT
ramcode_len equ $ - ramcode_src
        assert outi128_end == 0C400h    ; (pico/pcview.c: OUTI_END)

code_end:
        assert code_end < 7F00h
        assert code_end < 6000h          ; (the cartridge keeps 8 KB of it: pico/proto.h PT_ROM_SIZE)
        assert RAMCODE + ramcode_len < BUF4K
        ds 8000h-$, 0FFh
