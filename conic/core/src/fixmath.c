/* 固定小数点の計算（libm を使わない） */
#include "conic_internal.h"

static const int16_t sin_q14[91] = {
    0,286,572,857,1143,1428,1713,1997,2280,2563,2845,3126,3406,3686,3964,4240,4516,4790,5063,5334,5604,
    5872,6138,6402,6664,6924,7182,7438,7692,7943,8192,8438,8682,8923,9162,9397,9630,9860,10087,10311,10531,
    10749,10963,11174,11381,11585,11786,11982,12176,12365,12551,12733,12911,13085,13255,13421,13583,13741,
    13894,14044,14189,14330,14466,14598,14726,14849,14968,15082,15191,15296,15396,15491,15582,15668,15749,
    15826,15897,15964,16026,16083,16135,16182,16225,16262,16294,16322,16344,16362,16374,16382,16384};

/* tan(0..45 度) * 4096 */
static const int16_t tan_q12[46] = {
    0,71,143,215,286,358,431,503,576,649,722,796,871,946,1021,1098,1175,1252,1331,1410,1491,1572,1655,
    1739,1824,1910,1998,2087,2178,2270,2365,2461,2559,2660,2763,2868,2976,3087,3200,3317,3437,3561,3688,
    3820,3955,4096};

/* 2^(2^-i) * 2^30（i = 1..16） */
static const uint32_t exp2_frac_q30[16] = {
    1518500250u,1276901417u,1170923762u,1121280436u,1097253708u,1085434106u,1079572136u,1076653033u,
    1075196443u,1074468888u,1074105294u,1073923544u,1073832680u,1073787251u,1073764537u,1073753181u};

int32_t conic_sin_q14(int32_t deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    if (deg <= 90) return sin_q14[deg];
    if (deg <= 180) return sin_q14[180 - deg];
    if (deg <= 270) return -sin_q14[deg - 180];
    return -sin_q14[360 - deg];
}

int32_t conic_cos_q14(int32_t deg) { return conic_sin_q14(deg + 90); }

static int32_t atan_first_octant(int64_t num, int64_t den) {
    /* 0 <= num <= den。tan の表で一番近い度を探す */
    if (den == 0) return 0;
    int64_t t = (num * 4096 + den / 2) / den;
    int32_t best = 0;
    int64_t bestd = -1;
    for (int32_t d = 0; d <= 45; d++) {
        int64_t diff = t - tan_q12[d];
        if (diff < 0) diff = -diff;
        if (bestd < 0 || diff < bestd) { bestd = diff; best = d; }
    }
    return best;
}

int32_t conic_atan2_deg(int32_t y, int32_t x) {
    if (x == 0 && y == 0) return 0;
    int64_t ax = x < 0 ? -(int64_t)x : x;
    int64_t ay = y < 0 ? -(int64_t)y : y;
    int32_t a = ay <= ax ? atan_first_octant(ay, ax) : 90 - atan_first_octant(ax, ay);
    if (x >= 0 && y >= 0) return a % 360;
    if (x < 0 && y >= 0) return 180 - a;
    if (x < 0 && y < 0) return 180 + a;
    return (360 - a) % 360;
}

uint32_t conic_isqrt64(uint64_t v) {
    uint64_t r = 0;
    uint64_t bit = (uint64_t)1 << 62;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (uint32_t)r;
}

int32_t conic_log2_q16(uint32_t x) {
    if (x == 0) return -0x7FFFFFFF;
    int32_t ip = 31;
    while (!(x & 0x80000000u)) { x <<= 1; ip--; }
    /* x は [2^31, 2^32)。Q30 の [1,2) にする */
    uint64_t m = (uint64_t)x >> 1;
    int32_t result = ip * 65536;
    for (int32_t i = 15; i >= 0; i--) {
        m = (m * m) >> 30;
        if (m >= ((uint64_t)1 << 31)) { m >>= 1; result += 1 << i; }
    }
    return result;
}

uint32_t conic_exp2_q16(int32_t l) {
    if (l > 0) l = 0;
    int32_t ip = l >> 16;               /* 下へ丸める（負） */
    uint32_t frac = (uint32_t)(l - ip * 65536); /* 0..65535 */
    uint64_t r = (uint64_t)1 << 30;
    for (int32_t i = 0; i < 16; i++) {
        if (frac & (0x8000u >> i)) r = (r * exp2_frac_q30[i]) >> 30;
    }
    /* Q30 → Q16 で 2^ip 倍 */
    int32_t shift = 14 - ip;
    if (shift >= 63) return 0;
    return (uint32_t)(r >> shift);
}

int32_t conic_pow_permille(int32_t n, int32_t e) {
    if (n <= 0) return 0;
    if (n >= 1000) return 1000;
    if (e == 1000) return n;
    int32_t l = conic_log2_q16((uint32_t)n) - conic_log2_q16(1000); /* 負 */
    int64_t le = (int64_t)l * e / 1000;
    if (le < -32 * 65536) return 0;
    uint32_t y = conic_exp2_q16((int32_t)le);
    int32_t r = (int32_t)(((uint64_t)y * 1000 + 32768) >> 16);
    return r > 1000 ? 1000 : r;
}

int64_t conic_div_trunc(int64_t a, int64_t b) { return a / b; /* C の割り算は 0 に向けて切る */ }
