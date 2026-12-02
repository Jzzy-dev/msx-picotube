#!/bin/sh
# PicoAmp's "On the card" list, end to end: the simulator on a pty to PicoAmp's test
# build, whose script asks the cartridge about its card over the cable (vesp_card):
# its partitions, a folder (in parts), a movie's link, a deletion.
#   tests/usb_card_e2e.sh PICOAMP_TEST_BIN
set -e
PA=$1
C=/tmp/picotube_cardcfg SD=/tmp/picotube_cardsd
rm -rf $C $SD; mkdir -p $SD/MOVIES $SD/BIG /tmp/picotube_cardp2/FILMS
python3 - "$SD" <<'PY'
import struct, sys
sd = sys.argv[1]
def pk(t, b): return bytes([ord(t), len(b) & 255, len(b) >> 8]) + b
M = pk('M', bytes([2, 8, 128, 106]) + struct.pack('<H', 2500) + struct.pack('<I', 61000) + bytes([0, 0, 0, 1, 0]) + b'A film')
N = pk('N', bytes([1]) + struct.pack('<HHHb', 96, 64, 52, 0))
U = pk('U', b'https://www.youtube.com/watch?v=dQw4w9WgXcQ')
mv = b'PTV1' + M + N + U + pk('K', b'\0\0') + pk('Z', b'\0\0\0\0')
open(sd + '/MOVIES/A film.PTV', 'wb').write(mv)
open(sd + '/MOVIES/Gone.PTV', 'wb').write(mv)
for i in range(25): open(sd + '/BIG/film %02d with a long name to fill the answers.PTV' % i, 'wb').write(mv)
PY
PICOAMP_CONFIG=$C timeout 20 $PA "wait 100" > /dev/null 2>&1 || true
sed -i "s|^msx_port = .*|msx_port = 18779|" $C/picoamp.ini
rm -rf out_cardusb; mkdir out_cardusb
SIM_SCRIPT=usb SIM_USB_LOG=out_cardusb/picoamp.txt SIM_USB_PICOAMP=$PA SIM_USB_CFG=$C \
    SIM_USB_SCRIPT="msxlink on; usb on; wait 15000; usbcard V; usbcard L 0:/MOVIES; usbcard L 0:/BIG; usbcard L 0:/BIG	20; usbcard D 0:/MOVIES/Gone.PTV; usbcard L 1:; wait 60000" \
    SIM_SD=$SD SIM_SD_1=/tmp/picotube_cardp2 timeout 400 ./sim msx/PICOTUBE.ROM out_cardusb > out_cardusb/log.txt 2>&1 || true
L=out_cardusb/picoamp.txt
ok=0; bad() { echo "FAIL $1"; ok=1; }
grep -q "^usbcard ok: v 0: |v 1: GAMES|" $L || bad "the partitions (the simulated second one's label: GAMES)"
grep -q "|f 97 61000 8 128 106 96 64 52~https://www.youtube.com/watch?v=dQw4w9WgXcQ~A film.PTV|" $L || bad "a movie, its note and link"
[ "$(grep '^usbcard ok: .*long name' $L | head -1 | tr '|' '\n' | grep -c '^f ')" -ge 3 ] || bad "a big folder's first part"
grep '^usbcard ok: .*long name' $L | head -1 | grep -q "|+ [0-9]*|" || bad "a big folder: more to come"
grep -q "^usbcard ok: ok|" $L || bad "a deletion"
[ ! -e "$SD/MOVIES/Gone.PTV" ] || bad "the deleted movie is gone"
grep -q "^usbcard ok: d FILMS|.|" $L || bad "the second partition"
grep -q ", 0 with wrong bytes" out_cardusb/log.txt || bad "the MSX's pictures meanwhile"
[ $ok = 0 ] && echo "usb card e2e: ok"
exit $ok
