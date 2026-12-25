// A small command-line encoder on top of FDK AAC, for the AAC files of the corpus.
// usage: enc in.wav out.aac AOT BITRATE [TRANSPORT] [AFTERBURNER] [FRAME_LENGTH]
// TRANSPORT: 0 raw, 2 ADTS, 6 LATM, 10 LOAS.
#include <fdk-aac/aacenc_lib.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int c, char **v) {
    FILE *f = fopen(v[1], "rb"), *o = fopen(v[2], "wb"); uint8_t h[44]; if (fread(h, 1, 44, f) != 44) return 1;
    int ch = h[22], rate = h[24] | h[25] << 8 | h[26] << 16, aot = atoi(v[3]), br = atoi(v[4]), tt = c > 5 ? atoi(v[5]) : 2;
    HANDLE_AACENCODER e; if (aacEncOpen(&e, 0, ch)) return 2;
    int bad = 0;
    bad |= aacEncoder_SetParam(e, AACENC_AOT, aot); bad |= aacEncoder_SetParam(e, AACENC_SAMPLERATE, rate);
    bad |= aacEncoder_SetParam(e, AACENC_CHANNELMODE, ch == 6 ? MODE_1_2_2_1 : ch); bad |= aacEncoder_SetParam(e, AACENC_CHANNELORDER, 1);
    bad |= aacEncoder_SetParam(e, AACENC_BITRATE, br); bad |= aacEncoder_SetParam(e, AACENC_TRANSMUX, tt);
    if (c > 6) bad |= aacEncoder_SetParam(e, AACENC_AFTERBURNER, atoi(v[6])); if (c > 7) bad |= aacEncoder_SetParam(e, AACENC_GRANULE_LENGTH, atoi(v[7]));
    if (bad || aacEncEncode(e, 0, 0, 0, 0)) { printf("refused\n"); return 3; }
    AACENC_InfoStruct i; aacEncInfo(e, &i); printf("frame %u delay %u asc", i.frameLength, i.nDelay); for (unsigned k = 0; k < i.confSize; k++)
        printf(" %02x", i.confBuf[k]); printf("\n");
    short *pcm = malloc(i.frameLength * ch * 2); uint8_t out[20480];
    for (;;) {
        int n = fread(pcm, 2, i.frameLength * ch, f), sz = n * 2, id = IN_AUDIO_DATA, el = 2, oid = OUT_BITSTREAM_DATA, osz = sizeof out, oel = 1;
            void *ip = pcm, *op = out;
        AACENC_BufDesc ib = {1, &ip, &id, &sz, &el}, ob = {1, &op, &oid, &osz, &oel}; AACENC_InArgs ia = {n > 0 ? n : -1, 0}; AACENC_OutArgs oa = {0};
        if (aacEncEncode(e, &ib, &ob, &ia, &oa)) break;
        fwrite(out, 1, oa.numOutBytes, o);
    }
    aacEncClose(&e); return 0;
}
