// Stand-ins for FFmpeg functions that decoding music never needs: pictures, video, encoders, decryption, options given as text.
//
// Somewhere in FFmpeg a reference keeps each of them in the library, 200 KB in all on arm64. This file is linked before FFmpeg's own archives, so the
// linker takes these definitions and leaves the real ones out. Each stand-in returns what the real function returns when it refuses its input, so the
// caller carries on as with a file that has no such feature.
#include "libavcodec/avcodec.h"
#include "libavcodec/encode.h"
#include "libavcodec/exif.h"
#include "libavformat/asfcrypt.h"
#include "libavformat/avlanguage.h"
#include "libavutil/aes.h"
#include "libavutil/aes_ctr.h"
#include "libavutil/avstring.h"
#include "libavutil/eval.h"
#include "libavutil/hdr_dynamic_metadata.h"
#include "libavutil/iamf.h"
#include "libavutil/imgutils.h"
#include "libavutil/mem.h"
#include "libavutil/parseutils.h"
#include "libavutil/pixdesc.h"
#include "libavutil/sha.h"
#include "libavutil/tx_priv.h"
#include <stdio.h>
#include <stdlib.h>
#define NO AVERROR(ENOSYS)

// Transforms for integers and doubles. Every decoder in this build uses floats.
const FFTXCodelet *const ff_tx_codelet_list_double_c[] = {NULL};
const FFTXCodelet *const ff_tx_codelet_list_int32_c[] = {NULL};

// FFmpeg's version reads numbers as 128-bit floats. Only channel layouts written as text use it here, and they contain no fractions, so the function
// of the C library is enough.
int av_sscanf(const char *s, const char *format, ...) { va_list a; va_start(a, format); int r = vsscanf(s, format, a); va_end(a); return r; }

// Pictures and video
const AVPixFmtDescriptor *av_pix_fmt_desc_get(enum AVPixelFormat f) { return NULL; }
int av_get_bits_per_pixel(const AVPixFmtDescriptor *d) { return 0; }
int av_pix_fmt_get_chroma_sub_sample(enum AVPixelFormat f, int *h, int *v) { return NO; }
int av_pix_fmt_count_planes(enum AVPixelFormat f) { return NO; }
enum AVPixelFormat av_get_pix_fmt(const char *n) { return AV_PIX_FMT_NONE; }
const char *av_get_pix_fmt_name(enum AVPixelFormat f) { return NULL; }
const char *av_color_range_name(enum AVColorRange r) { return NULL; }
const char *av_color_primaries_name(enum AVColorPrimaries p) { return NULL; }
const char *av_color_transfer_name(enum AVColorTransferCharacteristic t) { return NULL; }
const char *av_color_space_name(enum AVColorSpace s) { return NULL; }
const char *av_chroma_location_name(enum AVChromaLocation l) { return NULL; }
enum AVChromaLocation av_chroma_location_pos_to_enum(int x, int y) { return AVCHROMA_LOC_UNSPECIFIED; }
int av_image_fill_linesizes(int l[4], enum AVPixelFormat f, int w) { return NO; }
int av_image_fill_plane_sizes(size_t s[4], enum AVPixelFormat f, int h, const ptrdiff_t l[4]) { return NO; }
int av_image_fill_pointers(uint8_t *d[4], enum AVPixelFormat f, int h, uint8_t *p, const int l[4]) { return NO; }
void av_image_copy(uint8_t *const d[4], const int dl[4], const uint8_t *const s[4], const int sl[4], enum AVPixelFormat f, int w, int h) {}
int av_image_check_size(unsigned w, unsigned h, int o, void *l) { return NO; }
int av_image_check_size2(unsigned w, unsigned h, int64_t m, enum AVPixelFormat f, int o, void *l) { return NO; }
int av_image_check_sar(unsigned w, unsigned h, AVRational s) { return NO; }
AVExifMetadata *av_exif_clone_ifd(const AVExifMetadata *i) { return NULL; }
void av_exif_free(AVExifMetadata *i) {}
int av_exif_get_entry(void *l, AVExifMetadata *i, uint16_t id, int f, AVExifEntry **v) { return NO; }
int32_t av_exif_get_tag_id(const char *n) { return -1; }
int av_exif_ifd_to_dict(void *l, const AVExifMetadata *i, AVDictionary **m) { return NO; }
int av_exif_orientation_to_matrix(int32_t *m, int o) { return NO; }
int av_exif_parse_buffer(void *l, const uint8_t *d, size_t s, AVExifMetadata *i, enum AVExifHeaderMode h) { return NO; }
int av_exif_remove_entry(void *l, AVExifMetadata *i, uint16_t id, int f) { return NO; }
int av_exif_write(void *l, const AVExifMetadata *i, AVBufferRef **b, enum AVExifHeaderMode h) { return NO; }
AVDynamicHDRPlus *av_dynamic_hdr_plus_alloc(size_t *s) { return NULL; }
int av_dynamic_hdr_plus_from_t35(AVDynamicHDRPlus *s, const uint8_t *d, size_t n) { return NO; }
AVDynamicHDRSmpte2094App5 *av_dynamic_hdr_smpte2094_app5_alloc(size_t *s) { return NULL; }
int av_dynamic_hdr_smpte2094_app5_from_t35(AVDynamicHDRSmpte2094App5 *s, const uint8_t *d, size_t n) { return NO; }

// Encoders
int avcodec_default_get_encode_buffer(AVCodecContext *c, AVPacket *p, int f) { return NO; }
void ff_encode_flush_buffers(AVCodecContext *c) {}
struct AVCodecInternal *ff_encode_internal_alloc(void) { return NULL; }
int ff_encode_preinit(AVCodecContext *c) { return NO; }
int ff_encode_receive_frame(AVCodecContext *c, AVFrame *f) { return NO; }

// Descriptions of immersive audio (IAMF), which only programs that write such files need.
const AVClass *av_iamf_audio_element_get_class(void) { return NULL; }
const AVClass *av_iamf_mix_presentation_get_class(void) { return NULL; }
AVIAMFAudioElement *av_iamf_audio_element_alloc(void) { return NULL; }
AVIAMFMixPresentation *av_iamf_mix_presentation_alloc(void) { return NULL; }
void av_iamf_audio_element_free(AVIAMFAudioElement **e) {}
void av_iamf_mix_presentation_free(AVIAMFMixPresentation **m) {}

// Options given as text. The engine passes none, but FFmpeg itself sets "threads" to "1" in one place. So whole numbers are understood; expressions are not.
int av_parse_video_size(int *w, int *h, const char *s) { return NO; }
int av_parse_video_rate(AVRational *r, const char *s) { return NO; }
int av_parse_color(uint8_t *c, const char *s, int n, void *l) { return NO; }
int av_parse_time(int64_t *t, const char *s, int d) { return NO; }
int av_expr_parse_and_eval(double *res, const char *s, const char *const *cn, const double *cv, const char *const *n1, double (*const *f1)(void *, double),
                           const char *const *n2, double (*const *f2)(void *, double, double), void *o, int lo, void *l) {
    char *end;
    *res = (double)strtoll(s, &end, 10);
    return end == s || *end ? NO : 0;
}
const char *ff_convert_lang_to(const char *lang, enum AVLangCodespace c) { return NULL; } // converts the language code of a tag

// Decryption. These functions are only called with a key, and the engine has no way to pass one.
struct AVSHA *av_sha_alloc(void) { return av_mallocz(1); }
int av_sha_init(struct AVSHA *c, int bits) { return NO; }
void av_sha_update(struct AVSHA *c, const uint8_t *d, size_t n) {}
void av_sha_final(struct AVSHA *c, uint8_t *d) {}
struct AVAES *av_aes_alloc(void) { return av_mallocz(1); }
int av_aes_init(struct AVAES *a, const uint8_t *k, int bits, int decrypt) { return NO; }
void av_aes_crypt(struct AVAES *a, uint8_t *d, const uint8_t *s, int n, uint8_t *iv, int decrypt) {}
struct AVAESCTR *av_aes_ctr_alloc(void) { return av_mallocz(1); }
int av_aes_ctr_init(struct AVAESCTR *a, const uint8_t *k) { return NO; }
void av_aes_ctr_free(struct AVAESCTR *a) { av_free(a); }
void av_aes_ctr_crypt(struct AVAESCTR *a, uint8_t *d, const uint8_t *s, int n) {}
void av_aes_ctr_set_full_iv(struct AVAESCTR *a, const uint8_t *iv) {}
void ff_asfcrypt_dec(const uint8_t key[20], uint8_t *d, int n) {}
