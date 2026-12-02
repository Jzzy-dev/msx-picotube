#!/bin/sh
# PicoTube's USB cable, end to end: the simulator (the cartridge and the MSX) on a
# pty to PicoAmp for Windows' test build (its USB cable, vesp.c), with real sockets
# to PicoAmp's own server: its movie folder, a movie playing, the speed test.
#   tests/usb_e2e.sh PICOAMP_TEST_BIN MOVIE.PTV [MOVIE2.PTV]
set -e
PA=$1; shift
C=/tmp/picotube_usbcfg M=/tmp/picotube_usbmovies
rm -rf $C $M; mkdir -p $M; cp "$@" $M/
PICOAMP_CONFIG=$C timeout 20 $PA "wait 100" > /dev/null 2>&1 || true
sed -i "s|^msx_port = .*|msx_port = 18779|; s|^movies = .*|movies = $M|" $C/picoamp.ini
rm -rf out_usb; mkdir out_usb
SIM_SCRIPT=usb SIM_USB_PICOAMP=$PA SIM_USB_CFG=$C SIM_USB_SCRIPT="msxlink on; usb on; wait 200000" \
    SIM_SD=${SIM_SD:-/tmp/simsd} timeout 400 ./sim msx/PICOTUBE.ROM out_usb > out_usb/log.txt 2>&1
tail -2 out_usb/log.txt
grep -q "the link: USB" out_usb/log.txt && grep -q ", 0 with wrong bytes" out_usb/log.txt && echo "usb e2e: ok"
