// The Fourier transform itself, for one number type: REAL, with v4 a vector of four of them and v8 a vector of WIDE.
// Included by audio_fft.c only.
//
// It is Stockham's algorithm: each pass reads one array and writes the other, and the result comes out in order without
// a final shuffle. Real and imaginary parts are kept in separate arrays, so that every pass can work on several values
// at once.
#ifdef __clang__
#pragma STDC FP_CONTRACT ON // fuse a * b + c where the processor can
#endif
typedef REAL v4 __attribute__((vector_size(4 * sizeof(REAL)), aligned(sizeof(REAL))));
typedef REAL v8 __attribute__((vector_size(WIDE * sizeof(REAL)), aligned(sizeof(REAL))));
#define INLINE static inline __attribute__((always_inline))
#define AT(p) (*(v4 *)(p))
#define CAT(p) (*(const v4 *)(p))
#define K(x) ((REAL)(x))

typedef struct {
    uint32_t n;
    int passes;
    int radix[24];
    REAL *tw[24];  // the twiddle factors of each pass: m groups of (radix - 1) pairs cos, -sin
    REAL *store;
} fft;

static fft *fft_new(uint32_t n) {
    fft *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    f->n = n;
    uint32_t left = n;
    // The first pass must have radix 4: its output fills the vectors that the other passes work on.
    while (left % 4 == 0) { f->radix[f->passes++] = 4; left /= 4; }
    if (left % 2 == 0) { f->radix[f->passes++] = 2; left /= 2; }
    while (left % 7 == 0) { f->radix[f->passes++] = 7; left /= 7; }
    while (left % 5 == 0) { f->radix[f->passes++] = 5; left /= 5; }
    while (left % 3 == 0) { f->radix[f->passes++] = 3; left /= 3; }
    size_t total = 0, len = n;
    for (int k = 0; k < f->passes; k++) { size_t m = len / (size_t)f->radix[k]; total += 2 * m * (size_t)(f->radix[k] - 1); len = m; }
    f->store = malloc(sizeof(REAL) * total);
    if (!f->store) { free(f); return NULL; }
    REAL *t = f->store;
    len = n;
    for (int k = 0; k < f->passes; k++) {
        size_t r = (size_t)f->radix[k], m = len / r;
        f->tw[k] = t;
        for (size_t j = 1; j < r; j++) for (size_t p = 0; p < m; p++) {
            double a = 2 * M_PI * (double)(p * j) / (double)len;
            // The first pass reads the factors of consecutive p as one vector; the others read those of consecutive j
            // for one p.
            size_t at = k == 0 ? (j - 1) * 2 * m + p : p * 2 * (r - 1) + 2 * (j - 1);
            t[at] = (REAL)cos(a);
            t[at + (k == 0 ? m : 1)] = (REAL)-sin(a);
        }
        t += 2 * m * (r - 1);
        len = m;
    }
    return f;
}
static void fft_free(fft *f) { if (f) { free(f->store); free(f); } }

#define TWIDDLE(yr, yi, tr, ti, wr, wi) do { __typeof__(tr) r_ = (tr), i_ = (ti); yr = r_ * (wr) - i_ * (wi); yi = r_ * (wi) + i_ * (wr); } while (0)

INLINE void first4(size_t m, const REAL *w, const REAL *xr, const REAL *xi, REAL *yr, REAL *yi) {
    for (size_t p = 0; p < m; p += 4) {
        // When m is not a multiple of 4, the last group overlaps the one before and writes the same values again.
        size_t q = p + 4 <= m ? p : m - 4;
        v4 ar = CAT(xr + q), ai = CAT(xi + q), br = CAT(xr + q + m), bi = CAT(xi + q + m), cr = CAT(xr + q + 2 * m), ci = CAT(xi + q + 2 * m),
            dr = CAT(xr + q + 3 * m), di = CAT(xi + q + 3 * m);
        v4 s0r = ar + cr, s0i = ai + ci, s1r = ar - cr, s1i = ai - ci, s2r = br + dr, s2i = bi + di, s3r = br - dr, s3i = bi - di;
        v4 or0 = s0r + s2r, oi0 = s0i + s2i, or1, oi1, or2, oi2, or3, oi3;
        TWIDDLE(or1, oi1, s1r + s3i, s1i - s3r, CAT(w + q), CAT(w + m + q));
        TWIDDLE(or2, oi2, s0r - s2r, s0i - s2i, CAT(w + 2 * m + q), CAT(w + 3 * m + q));
        TWIDDLE(or3, oi3, s1r - s3i, s1i + s3r, CAT(w + 4 * m + q), CAT(w + 5 * m + q));
        #define TURN(o0, o1, o2, o3, y) do { \
            v4 a = __builtin_shufflevector(o0, o1, 0, 4, 2, 6), b = __builtin_shufflevector(o0, o1, 1, 5, 3, 7), \
               c = __builtin_shufflevector(o2, o3, 0, 4, 2, 6), d = __builtin_shufflevector(o2, o3, 1, 5, 3, 7); \
            AT(y) = __builtin_shufflevector(a, c, 0, 1, 4, 5); AT(y + 4) = __builtin_shufflevector(b, d, 0, 1, 4, 5); \
            AT(y + 8) = __builtin_shufflevector(a, c, 2, 3, 6, 7); AT(y + 12) = __builtin_shufflevector(b, d, 2, 3, 6, 7); } while (0)
        TURN(or0, or1, or2, or3, yr + 4 * q);
        TURN(oi0, oi1, oi2, oi3, yi + 4 * q);
    }
}

// One pass of radix R over m groups of s values each. s is always a multiple of 4.
#define PASS(R, BODY) \
INLINE void pass##R(size_t m, size_t s, const REAL *w, const REAL *xr, const REAL *xi, REAL *yr, REAL *yi) { \
    for (size_t p = 0; p < m; p++, w += 2 * (R - 1)) { \
        const REAL *ir = xr + s * p, *ii = xi + s * p; \
        REAL *jr = yr + s * R * p, *ji = yi + s * R * p; \
        const size_t d = s * m; \
        if (s % WIDE == 0) { typedef v8 vec; for (size_t q = 0; q < s; q += WIDE) { BODY } } \
        else { typedef v4 vec; for (size_t q = 0; q < s; q += 4) { BODY } } \
    } \
}
#define IN(k) vec r##k = *(const vec *)(ir + q + d * k), i##k = *(const vec *)(ii + q + d * k)
#define OUT0(tr, ti) *(vec *)(jr + q) = (tr); *(vec *)(ji + q) = (ti)
#define OUT(k, tr, ti) do { vec a_, b_; TWIDDLE(a_, b_, tr, ti, w[2 * k - 2], w[2 * k - 1]); \
        *(vec *)(jr + q + s * k) = a_; *(vec *)(ji + q + s * k) = b_; } while (0)

PASS(2, IN(0); IN(1); OUT0(r0 + r1, i0 + i1); OUT(1, r0 - r1, i0 - i1);)
PASS(3, IN(0); IN(1); IN(2);
    vec sr = r1 + r2; vec si = i1 + i2; vec er = (r1 - r2) * K(0.86602540378443864676); vec ei = (i1 - i2) * K(0.86602540378443864676);
    vec cr = r0 - sr * K(0.5); vec ci = i0 - si * K(0.5);
    OUT0(r0 + sr, i0 + si); OUT(1, cr + ei, ci - er); OUT(2, cr - ei, ci + er);)
PASS(4, IN(0); IN(1); IN(2); IN(3);
    vec ar = r0 + r2; vec ai = i0 + i2; vec br = r0 - r2; vec bi = i0 - i2; vec cr = r1 + r3; vec ci = i1 + i3; vec er = r1 - r3; vec ei = i1 - i3;
    OUT0(ar + cr, ai + ci); OUT(1, br + ei, bi - er); OUT(2, ar - cr, ai - ci); OUT(3, br - ei, bi + er);)
#define C51 K(0.30901699437494742410)
#define C52 K(-0.80901699437494742410)
#define S51 K(0.95105651629515357212)
#define S52 K(0.58778525229247312917)
PASS(5, IN(0); IN(1); IN(2); IN(3); IN(4);
    vec ar = r1 + r4; vec ai = i1 + i4; vec br = r2 + r3; vec bi = i2 + i3; vec cr = r1 - r4; vec ci = i1 - i4; vec er = r2 - r3; vec ei = i2 - i3;
    vec ur = r0 + ar * C51 + br * C52; vec ui = i0 + ai * C51 + bi * C52; vec vr = r0 + ar * C52 + br * C51; vec vi = i0 + ai * C52 + bi * C51;
    vec pr = cr * S51 + er * S52; vec pi = ci * S51 + ei * S52; vec tr = cr * S52 - er * S51; vec ti = ci * S52 - ei * S51;
    OUT0(r0 + ar + br, i0 + ai + bi);
    OUT(1, ur + pi, ui - pr); OUT(2, vr + ti, vi - tr); OUT(3, vr - ti, vi + tr); OUT(4, ur - pi, ui + pr);)
#define C71 K(0.62348980185873353053)
#define C72 K(-0.22252093395631440429)
#define C73 K(-0.90096886790241912624)
#define S71 K(0.78183148246802980871)
#define S72 K(0.97492791218182360702)
#define S73 K(0.43388373911755812048)
PASS(7, IN(0); IN(1); IN(2); IN(3); IN(4); IN(5); IN(6);
    vec ar = r1 + r6; vec ai = i1 + i6; vec br = r2 + r5; vec bi = i2 + i5; vec cr = r3 + r4; vec ci = i3 + i4;
    vec er = r1 - r6; vec ei = i1 - i6; vec fr = r2 - r5; vec fi = i2 - i5; vec gr = r3 - r4; vec gi = i3 - i4;
    vec u1r = r0 + ar * C71 + br * C72 + cr * C73; vec u1i = i0 + ai * C71 + bi * C72 + ci * C73;
    vec u2r = r0 + ar * C72 + br * C73 + cr * C71; vec u2i = i0 + ai * C72 + bi * C73 + ci * C71;
    vec u3r = r0 + ar * C73 + br * C71 + cr * C72; vec u3i = i0 + ai * C73 + bi * C71 + ci * C72;
    vec p1r = er * S71 + fr * S72 + gr * S73; vec p1i = ei * S71 + fi * S72 + gi * S73;
    vec p2r = er * S72 - fr * S73 - gr * S71; vec p2i = ei * S72 - fi * S73 - gi * S71;
    vec p3r = er * S73 - fr * S71 + gr * S72; vec p3i = ei * S73 - fi * S71 + gi * S72;
    OUT0(r0 + ar + br + cr, i0 + ai + bi + ci);
    OUT(1, u1r + p1i, u1i - p1r); OUT(2, u2r + p2i, u2i - p2r); OUT(3, u3r + p3i, u3i - p3r);
    OUT(4, u3r - p3i, u3i + p3r); OUT(5, u2r - p2i, u2i + p2r); OUT(6, u1r - p1i, u1i + p1r);)

INLINE void run(const fft *f, REAL *re, REAL *im, REAL *work) {
    REAL *xr = re, *xi = im, *yr = work, *yi = work + f->n;
    size_t len = f->n, s = 1;
    for (int k = 0; k < f->passes; k++) {
        size_t r = (size_t)f->radix[k], m = len / r;
        const REAL *w = f->tw[k];
        if (k == 0) {
            if (m >= 4) first4(m, w, xr, xi, yr, yi);
            else for (size_t p = 0; p < m; p++) { // lengths under 16
                REAL ar = xr[p], ai = xi[p], br = xr[p + m], bi = xi[p + m], cr = xr[p + 2 * m], ci = xi[p + 2 * m], dr = xr[p + 3 * m], di = xi[p + 3 * m];
                REAL o[4][2] = {{ar + br + cr + dr, ai + bi + ci + di}, {ar - cr + (bi - di), ai - ci - (br - dr)},
                    {ar + cr - br - dr, ai + ci - bi - di}, {ar - cr - (bi - di), ai - ci + (br - dr)}};
                yr[4 * p] = o[0][0]; yi[4 * p] = o[0][1];
                for (size_t j = 1; j < 4; j++) {
                    REAL c = w[(j - 1) * 2 * m + p], n = w[(j - 1) * 2 * m + m + p];
                    yr[4 * p + j] = o[j][0] * c - o[j][1] * n;
                    yi[4 * p + j] = o[j][0] * n + o[j][1] * c;
                }
            }
        } else switch (r) {
            case 2: pass2(m, s, w, xr, xi, yr, yi); break;
            case 3: pass3(m, s, w, xr, xi, yr, yi); break;
            case 4: pass4(m, s, w, xr, xi, yr, yi); break;
            case 5: pass5(m, s, w, xr, xi, yr, yi); break;
            default: pass7(m, s, w, xr, xi, yr, yi); break;
        }
        REAL *t = xr; xr = yr; yr = t;
        t = xi; xi = yi; yi = t;
        len = m;
        s *= r;
    }
    if (xr != re) { memcpy(re, xr, sizeof(REAL) * f->n); memcpy(im, xi, sizeof(REAL) * f->n); }
}
