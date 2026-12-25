// Hides gaps where samples are lost: the music on both sides continues into the gap and fades, so that nothing clicks.
// Good samples are never changed. Also judges whether a block is too loud to be music, for formats without checksums.
#pragma once
#include "audio_in.h"

enum { AE_FADE = 512, AE_PAST = 512 }; // longest fade, and how much of the past is used to continue a signal, both in frames
typedef struct ae_conceal {
    // The last good frames, in the format the decoder gave them.
    ae_kind kind;
    int shift;
    size_t past;                     // how many frames are kept, at most AE_PAST
    uint8_t raw[AE_MAX_CHANNELS][AE_PAST * 8];
    // The gap.
    uint64_t length, at;             // frames in the gap so far, and how many of them were read
    bool open;                       // the gap may still grow
    uint32_t fade, out, in;          // fade: longest fade at this rate. out, in: the fades at the start and the end of this gap
    // tail continues the music before the gap. lead continues the music after it backwards in time.
    double tail[AE_MAX_CHANNELS][AE_FADE], lead[AE_MAX_CHANNELS][AE_FADE];
    // How loud the music is, for formats that cannot tell broken packets from good ones.
    double level, before[2];         // level: now. before: half a second to a second ago, and up to half a second ago
    double was;                      // the level before the last block, restored if that block turns out to be broken
    uint64_t since;                  // frames since before was updated
    uint64_t wary, muted;            // frames during which to stay suspicious; frames silenced in a row for being too loud
} ae_conceal;
void ae_conceal_keep(ae_conceal *c, const ae_block *b, uint32_t channels);           // remembers the end of a good block
void ae_conceal_begin(ae_conceal *c, uint32_t channels, uint32_t rate);              // a gap starts; the caller then adds to length
void ae_conceal_end(ae_conceal *c, const ae_block *next, uint32_t channels);         // the gap ends; next: the block after it, or NULL
void ae_conceal_read(ae_conceal *c, uint32_t channels, size_t n, double *const out[AE_MAX_CHANNELS]); // gives n frames of the gap
int ae_conceal_loud(ae_conceal *c, const ae_block *b, uint32_t channels, uint32_t rate); // 2: too loud to be music. 1: suddenly loud. 0: normal
bool ae_conceal_stops(const ae_block *b, const ae_block *next, uint32_t channels);
void ae_foretell(const double *x, size_t have, double *y, size_t n); // continues x by n samples; have <= AE_PAST
double ae_conceal_peak(const ae_block *b, uint32_t channels); // the largest sample, 1 being full scale
