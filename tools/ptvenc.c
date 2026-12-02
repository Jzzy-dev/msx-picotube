// PicoTube - tools/ptvenc.c - raw RGB pictures (from ffmpeg) to a PicoTube
// movie's pictures (NAME.PTV, see pico/movie.c), with PicoAmp's encoder
// (pico/vstream.c, through ptvwrite.c). tools/ptv_convert.py runs it.
//
//   ffmpeg ... -f rawvideo -pix_fmt rgb24 - | ptvenc -o NAME.PTV -s 8 -w 128 -h 84
//          -bw 128 -bh 106 -fps 25 -t "the title" -T 224000 [-k 5000] [-b 0] [-still 0] [-a sound.mp3] [-r 64]
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ptvwrite.h"
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#endif

static void usage(void)
{
    fprintf(stderr, "ptvenc -o out.ptv -s 5|8 -w W -h H -bw BOXW -bh BOXH -fps F -t TITLE -T TOTAL_MS [-k KEY_MS] [-b BRIGHT] [-still N] [-a SOUND.MP3] [-r KB_S]\n"
                    "  (raw RGB pictures of W x H on stdin; -a: the sound inside the movie;\n"
                    "   -r: at most KB_S KB a second, e.g. 64 for the cartridge's WiFi)\n");
    exit(2);
}

int main(int argc, char **argv)
{
    const char *out = NULL, *title = "", *sound = NULL;
    int screen = 8, w = 0, h = 0, bw = 128, bh = 106, bright = 0, still = 0, rate = 0;
    double fps = 25;
    unsigned total = 0, key_ms = 5000;
    for (int i = 1; i < argc; i++)
    {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!v) usage();
        if (!strcmp(a, "-o")) out = v;
        else if (!strcmp(a, "-s")) screen = atoi(v);
        else if (!strcmp(a, "-w")) w = atoi(v);
        else if (!strcmp(a, "-h")) h = atoi(v);
        else if (!strcmp(a, "-bw")) bw = atoi(v);
        else if (!strcmp(a, "-bh")) bh = atoi(v);
        else if (!strcmp(a, "-fps")) fps = atof(v);
        else if (!strcmp(a, "-t")) title = v;
        else if (!strcmp(a, "-T")) total = (unsigned)strtoul(v, NULL, 10);
        else if (!strcmp(a, "-k")) key_ms = (unsigned)strtoul(v, NULL, 10);
        else if (!strcmp(a, "-b")) bright = atoi(v);
        else if (!strcmp(a, "-still")) still = atoi(v);
        else if (!strcmp(a, "-a")) sound = v;
        else if (!strcmp(a, "-r")) rate = atoi(v);
        else usage();
        i++;
    }
    if (!out || w < 2 || h < 1 || w > VS_MAX_W || h > VS_MAX_H || fps <= 0 || (screen != 5 && screen != 8)) usage();
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    ptvw p;
    if (!ptvw_open(&p, out, screen, bw, bh, fps, total, key_ms, title, bright, still, sound != NULL)) { perror(out); return 1; }
    ptvw_note(&p, sound ? ptvw_mp3_kbps(sound) : 0, rate > 0 ? (unsigned)rate : 0, bright);
    if (sound && !ptvw_sound(&p, sound)) { perror(sound); return 1; }
    if (rate > 0) ptvw_limit(&p, (unsigned)rate);
    size_t fsz = (size_t)w * h * 3;
    uint8_t *rgb = malloc(fsz);
    while (fread(rgb, 1, fsz, stdin) == fsz)
        if (!ptvw_picture(&p, rgb, w, h)) break;
    unsigned long n = p.pictures, bytes = p.bytes;
    if (!ptvw_close(&p)) { perror(out); return 1; }
    fprintf(stderr, "ptvenc: %lu pictures, %lu KB (%.0f bytes a picture)\n", n, bytes / 1024, n ? (double)bytes / n : 0);
    return n ? 0 : 1;
}
