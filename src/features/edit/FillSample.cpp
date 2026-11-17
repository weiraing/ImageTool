// 抹除算法之三：取样修补（AntiWatermark rdAI / mode 3；图内块匹配纹理合成，非神经网络）。
// 逐函数复刻原版引擎（与原版输出全 0 差）；无多尺度金字塔，随机性 = 固定初值 1 的
// MSVC CRT rand（原版此路径从不 srand），完全确定。

#include "features/edit/InpaintInternal.h"

#include <QImage>
#include <QtGlobal>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

#if defined(__SSE2__) || (defined(_MSC_VER) && defined(_M_X64))
#include <emmintrin.h>
#define AI_HAS_SSE2 1
#endif

// AVX2 只用于 MSE 内核，按函数加 target 属性 + 运行时 __builtin_cpu_supports 分派，
// 不全局开 -mavx2（老 CPU 上不会执行到非法指令）。
#if defined(__x86_64__) && defined(__GNUC__) && !defined(__AVX2__)
#include <immintrin.h>
#define AI_HAS_AVX2 1
#define AI_AVX2_TARGET __attribute__((target("avx2")))
#define AI_AVX2_INLINE inline __attribute__((always_inline, target("avx2")))
#elif defined(__AVX2__)
#include <immintrin.h>
#define AI_HAS_AVX2 1
#define AI_AVX2_TARGET
#define AI_AVX2_INLINE inline __attribute__((always_inline))
#else
#define AI_HAS_AVX2 0
#define AI_AVX2_TARGET
#define AI_AVX2_INLINE inline
#endif

// MSE 内核每个候选调一次（千万级），必须内联进搜索循环：函数调用+序言本身就和
// 一行的计算量同量级。GCC 对大函数默认不内联，所以显式强制。
#if defined(__GNUC__)
#define AI_FORCE_INLINE inline __attribute__((always_inline))
#elif defined(_MSC_VER)
#define AI_FORCE_INLINE __forceinline
#else
#define AI_FORCE_INLINE inline
#endif

namespace algo {
namespace detail {

// → flood（7 层环形外扩）→ 逐 seed 区域生长/插值填充 → synth（半径 7→3→1 块匹配）。
// ⚠️ mode 3 从不 srand（CRT state = 1），结果可复现 —— 别加种子开关。
constexpr quint32 kSampleRandSeed = 1;

struct SamplePt {
    int x = 0;
    int y = 0;
};

// 原版 rects 的元素：20 字节 = { x, y, priority, dx, dy }。
// ⚠️ 键成员必须叫 `key` —— 上面的 MSVC 排序模板按 `.key` 取比较键。
struct SampleRect {
    int x = 0;
    int y = 0;
    int key = 0;   // 原版 rect[2]：prep 里 = 8 邻域颜色方差 + 1；填好后置 0
    int dx = 0;
    int dy = 0;
};

// 矩形（原版到处用 4 个 int 的裸数组；`x1 < x0` 表示「空」）。
struct SampleBox {
    int x0 = 0;
    int y0 = 0;
    int x1 = -1;
    int y1 = -1;
};

// FUN_10006d90 里 `new(0x30)` 的区域记录（12 个 int）。
// 原版布局：[+0x00] 点序列 [+0x0c] 累加和 [+0x1c] 当前均值
struct SampleRegion {
    std::vector<SamplePt> pts;
    int sum[4] = { 0, 0, 0, 0 };
    int color[4] = { 0, 0, 0, 0 };
    int minx = 0, miny = 0, maxx = 0, maxy = 0;

    int boxW() const { return maxx - minx + 1; }
    int boxH() const { return maxy - miny + 1; }
};

// FUN_10006980 建的「区域表」记录（原版 32 B = 8 个 int）：
// ⚠️ 原版区域表是一次性 malloc 的固定缓冲（8192 条），`count` 归零后旧记录
struct SampleRec {
    int x = 0;
    int y = 0;
    int hits = 0;
    int lenA = 1;
    int lenB = 1;
    quint32 color = 0;
    quint32 ref1 = 0;
    quint32 ref2 = 0;
};

// 原版 +0x50 的 jobs 向量元素 = { 标记, rect }。掩码路径下只有一个全图 job。
struct SampleJob {
    int flag = 0;
    SampleBox box;
};

// FUN_10009450 的「模板」：(2r+1)² 的像素快照 + 「已知」掩码 + 计数。
struct SampleTmpl {
    int r = 0;
    int n = 0;
    // n 上取整到 4（2r+1 恒为奇数 ⇒ nPad > n）。SIMD 路径的 u16/known16 按行 stride
    // nPad*4 存 —— 补零伪像素的 known16=0，无论候选读到什么值贡献恒 0，标量尾巴消失。
    int nPad = 0;
    int cnt = 0;
    int pix[225 * 4] = { 0 };
    // pix 的 16 位镜像（值恒 0..255）：SIMD 路径直接读，省掉每个候选每次的字节→字展开。
    // known16 = 掩码按通道展开 4 倍，值 0 / -1，SIMD 路径直接 and 进差值。
    // ⚠️ 必须由 sampleTmplBuild 一起填（sampleMseSumAt 各路径共用同一份语义）。
    qint16 u16[16 * 16 * 4] = { 0 };
    qint16 known16[16 * 16 * 4] = { 0 };
    quint8 known[225] = { 0 };
    // 每行的已知像素数（= n 整行已知、= 0 整行未知）。整行未知时候选行根本不用读
    // （贡献恒 0）；整行已知时中间整组不用再套 known 掩码 —— 合成阶段洞内模板
    // 大部分行属于这两种。
    int rowKnown[225] = { 0 };
    // 已知行按「已知像素数降序」排好的遍历序（+ 行字节偏移，省掉每行一次乘法）。
    // 和是顺序无关的，所以换序不改变结果；但前缀和涨得更快 ⇒ 更早达到放弃阈值、
    // 少算若干行。n 恒 ≤ 15（2r+1，r ≤ 7）。
    int rowIdx[16] = { 0 };
    int rowOff[16] = { 0 };      // rowIdx[q] * imgStride
    int rowT16[16] = { 0 };      // rowIdx[q] * nPad4（u16/known16 共用）
    int nRowKnown = 0;
};

// 引擎对象（原版 = `*(int*)(ctx+0)` 那块）。
struct SampleEng {
    int w = 0;
    int h = 0;
    int imgStride = 0;
    std::vector<quint8> img;

    int stStride = 0;
    int stOff = 0;
    std::vector<quint8> st;

    std::vector<SampleRect> rects;
    std::vector<SamplePt> seeds;
    std::vector<SampleBox> spans;
    std::vector<SampleBox> v84;
    std::vector<SampleBox> v90;
    SampleBox r2;
    SampleBox safe;
    std::vector<SampleRec> regions;     // 原版的固定缓冲（模拟：只增不减，保留陈旧记录）
    int nreg = 0;
    int flag71 = 1;
    int r = 0;
    M2Rand rng { kSampleRandSeed };
};

inline int sampleSt(const SampleEng &e, int x, int y)
{
    return e.st[size_t(e.stOff + y * e.stStride + x)];
}

inline void sampleSset(SampleEng &e, int x, int y, int v)
{
    e.st[size_t(e.stOff + y * e.stStride + x)] = quint8(v & 0xFF);
}

// ⚠️ 缓冲四周必须留 kSamplePad 像素白：原版无边界检查，掩码贴边时邻居访问会到
constexpr int kSamplePad = 20;

inline quint8 *samplePx(SampleEng &e, int x, int y)
{
    return e.img.data() + ptrdiff_t(y + kSamplePad) * e.imgStride
           + ptrdiff_t(x + kSamplePad) * 4;
}

inline const quint8 *samplePx(const SampleEng &e, int x, int y)
{
    return e.img.data() + ptrdiff_t(y + kSamplePad) * e.imgStride
           + ptrdiff_t(x + kSamplePad) * 4;
}

inline int sampleIget(const SampleEng &e, int x, int y)
{
    const quint8 *p = samplePx(e, x, y);
    return int(quint32(p[0]) | (quint32(p[1]) << 8) | (quint32(p[2]) << 16)
               | (quint32(p[3]) << 24));
}

inline void sampleIset(SampleEng &e, int x, int y, int v)
{
    quint8 *p = samplePx(e, x, y);
    const quint32 u = quint32(v);
    p[0] = quint8(u);
    p[1] = quint8(u >> 8);
    p[2] = quint8(u >> 16);
    p[3] = quint8(u >> 24);
}

// 原版无边界检查；越界下标是 UB，这里夹 0 兜底（参考用例不触发）。
//    sampleClampReg = nreg（原版自带的判空写法）。
inline int sampleRegIdx(const SampleEng &e, int idx)
{
    return (idx >= 0 && idx < int(e.regions.size())) ? idx : 0;
}

inline int sampleClampReg(const SampleEng &e, int idx)
{
    return (idx >= 0 && idx < e.nreg) ? idx : 0;
}

// FUN_10009450 —— 模板/候选 4 通道 MSE。
void sampleTmplBuild(const SampleEng &e, SampleTmpl &t, int rx, int ry, int r)
{
    t.r = r;
    t.n = 2 * r + 1;
    t.nPad = (t.n + 3) & ~3;
    t.cnt = 0;
    for (int j = 0; j < t.n; ++j) {
        const quint8 *src = samplePx(e, rx - r, ry - r + j);
        const quint8 *sst = e.st.data()
                            + size_t(e.stOff + (ry - r + j) * e.stStride + (rx - r));
        int rowKnown = 0;
        for (int i = 0; i < t.n; ++i) {
            const int k = j * t.n + i;
            int *dst = t.pix + k * 4;
            const int su = (j * t.nPad + i) * 4;   // u16/known16 按 nPad 步长存
            for (int c = 0; c < 4; ++c) {
                const int v = src[i * 4 + c];
                dst[c] = v;
                t.u16[su + c] = qint16(v);
            }
            const int s = sst[i];
            if ((s & 0xC0) == 0 || (s & 0x10) != 0 || r <= (s & 0xF)) {
                t.known[k] = 1;
                t.known16[su] = t.known16[su + 1] = t.known16[su + 2] = t.known16[su + 3] = -1;
                ++t.cnt;
                ++rowKnown;
            } else {
                t.known[k] = 0;
                t.known16[su] = t.known16[su + 1] = t.known16[su + 2] = t.known16[su + 3] = 0;
            }
        }
        // 补零伪像素：u16/known16 全 0（known16=0 ⇒ 无论候选读到什么都贡献 0）
        for (int i = t.n; i < t.nPad; ++i) {
            const int su = (j * t.nPad + i) * 4;
            t.u16[su] = t.u16[su + 1] = t.u16[su + 2] = t.u16[su + 3] = 0;
            t.known16[su] = t.known16[su + 1] = t.known16[su + 2] = t.known16[su + 3] = 0;
        }
        t.rowKnown[j] = rowKnown;
    }
    t.nRowKnown = 0;
    for (int j = 0; j < t.n; ++j) {
        if (t.rowKnown[j] == 0)
            continue;
        int p = t.nRowKnown++;
        while (p > 0 && t.rowKnown[t.rowIdx[p - 1]] < t.rowKnown[j]) {
            t.rowIdx[p] = t.rowIdx[p - 1];
            --p;
        }
        t.rowIdx[p] = j;
    }
    const int nPad4 = t.nPad * 4;
    for (int q = 0; q < t.nRowKnown; ++q) {
        t.rowOff[q] = t.rowIdx[q] * e.imgStride;
        t.rowT16[q] = t.rowIdx[q] * nPad4;
    }
}

// 组数在编译期定死：nPad 只可能是 16/8/4（r = 7/3/1），于是组循环整段展开成
// 直线代码。实测运行期 nPad 的带分支循环比展开慢一倍 —— 这是本模块最大的单项收益。
template <int NPAD>
struct SampleShape {
    static constexpr int kN = NPAD - 1;                 // 2r+1
    static constexpr int kFullEnd = (kN / 4) * 4;        // [0, kFullEnd) 的组不含补零伪像素
};

// 候选窗口（左上角 srcBase）的平方差累加和（**未除 cnt** 的原始 sum）。部分和一旦达到
// thresh 就提前放弃返回 -1 —— 平方差恒非负、逐行累加单调不减，所以「部分和 ≥ thresh」
// 蕴含完整 sum ≥ thresh。配合 thresh = max(best+1, 0x11) * cnt 使用可精确复刻原版
// 搜索的两条短路语义（见 sampleSearch 内注释），输出逐字节不变（erasehash 回归兜底）。
// ⚠️ 调用方必须先确认 `t.cnt != 0`（原版在这里会除零崩）。
// SIMD 路径与标量逐位一致：32 位累加无溢出（≤900 项 × 65025 ≈ 5.85e7 < 2^31），
// 整数加法可结合交换，求和顺序无关。
// srcBase 由调用方算好（搜索的 x 循环里按 +4 递推），内核里不再做乘加。
template <int NPAD>
AI_FORCE_INLINE int sampleMseSumAt([[maybe_unused]] const SampleEng &e, const SampleTmpl &t,
                                   const quint8 *srcBase, qint64 thresh)
{
    int sum = 0;
#ifdef AI_HAS_SSE2
    const __m128i zero = _mm_setzero_si128();
    // sum ≤ 900 通道 × 65025 < 2^31，所以 64 位阈值夹到 int 后判据等价，省掉 movslq
    const int th = (thresh > 0x7FFFFFFF) ? 0x7FFFFFFF : int(thresh);
    for (int q = 0; q < t.nRowKnown; ++q) {
        const int j = t.rowIdx[q];
        const quint8 *srcRow = srcBase + t.rowOff[q];
        const qint16 *t16 = t.u16 + t.rowT16[q];
        const qint16 *k16row = t.known16 + t.rowT16[q];
        // 双累加器：madd→paddd 的串行链是每组的延迟瓶颈，lo/hi 分开让两条链交错
        __m128i accLo = zero;
        __m128i accHi = zero;
        int i = 0;
        if (t.rowKnown[j] == SampleShape<NPAD>::kN) {
            // 整行已知：前 kFullEnd 组免掩码，去掉内层每组的掩码分支
            for (; i < SampleShape<NPAD>::kFullEnd; i += 4) {
                const __m128i cv = _mm_loadu_si128(reinterpret_cast<const __m128i *>(srcRow + i * 4));
                const __m128i dlo = _mm_sub_epi16(
                    _mm_unpacklo_epi8(cv, zero),
                    _mm_loadu_si128(reinterpret_cast<const __m128i *>(t16 + i * 4)));
                const __m128i dhi = _mm_sub_epi16(
                    _mm_unpackhi_epi8(cv, zero),
                    _mm_loadu_si128(reinterpret_cast<const __m128i *>(t16 + i * 4 + 8)));
                accLo = _mm_add_epi32(accLo, _mm_madd_epi16(dlo, dlo));
                accHi = _mm_add_epi32(accHi, _mm_madd_epi16(dhi, dhi));
            }
        }
        // 尾组（含补零伪像素）与部分已知行：走掩码，known16=0 保证贡献 0
        for (; i + 4 <= NPAD; i += 4) {
            const __m128i cv = _mm_loadu_si128(reinterpret_cast<const __m128i *>(srcRow + i * 4));
            const __m128i dlo = _mm_and_si128(
                _mm_sub_epi16(_mm_unpacklo_epi8(cv, zero),
                              _mm_loadu_si128(reinterpret_cast<const __m128i *>(t16 + i * 4))),
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(k16row + i * 4)));
            const __m128i dhi = _mm_and_si128(
                _mm_sub_epi16(_mm_unpackhi_epi8(cv, zero),
                              _mm_loadu_si128(reinterpret_cast<const __m128i *>(t16 + i * 4 + 8))),
                _mm_loadu_si128(reinterpret_cast<const __m128i *>(k16row + i * 4 + 8)));
            accLo = _mm_add_epi32(accLo, _mm_madd_epi16(dlo, dlo));
            accHi = _mm_add_epi32(accHi, _mm_madd_epi16(dhi, dhi));
        }
        // 行粒度放弃检查：平方差非负、行内部分和单调不减 ⇒ 行尾判据与「任意组已超阈」等价。
        const __m128i racc = _mm_add_epi32(accLo, accHi);
        const __m128i h = _mm_add_epi32(racc, _mm_srli_si128(racc, 8));
        sum += _mm_cvtsi128_si32(_mm_add_epi32(h, _mm_srli_si128(h, 4)));
        if (sum >= th)
            return -1;
    }
#else
    const ptrdiff_t off = srcBase - e.img.data();
    const int cx = int((off % e.imgStride) / 4) - kSamplePad + t.r;
    const int cy = int(off / e.imgStride) - kSamplePad + t.r;
    for (int j = 0; j < t.n; ++j) {
        if (t.rowKnown[j] == 0)
            continue;
        const quint8 *src = samplePx(e, cx - t.r, cy - t.r + j);
        const bool fullRow = t.rowKnown[j] == t.n;
        for (int i = 0; i < t.n; ++i) {
            if (!fullRow && !t.known[j * t.n + i])
                continue;
            const quint8 *sp = src + i * 4;
            const int *tp = t.pix + (j * t.n + i) * 4;
            for (int c = 0; c < 4; ++c) {
                const int d = int(sp[c]) - tp[c];
                sum += d * d;
            }
        }
        if (sum >= thresh)
            return -1;
    }
#endif
    return sum;
}

#if AI_HAS_AVX2
// AVX2 内核：每 4 像素 vpmovzxbw 一次得到 16 个 16 位通道，模板/掩码各只需 1 次
// 32 字节 load。相比 SSE2 版每组 5 次 load + 17 条指令，正好减半。整数运算逐位一致。
template <int NPAD>
AI_AVX2_INLINE int sampleMseSumAvx2(const SampleTmpl &t, const quint8 *srcBase, qint64 thresh)
{
    int sum = 0;
    // sum ≤ 900 通道 × 65025 < 2^31，所以 64 位阈值夹到 int 后判据等价，省掉 movslq
    const int th = (thresh > 0x7FFFFFFF) ? 0x7FFFFFFF : int(thresh);
    for (int q = 0; q < t.nRowKnown; ++q) {
        const int j = t.rowIdx[q];
        const quint8 *srcRow = srcBase + t.rowOff[q];
        const qint16 *t16 = t.u16 + t.rowT16[q];
        const qint16 *k16row = t.known16 + t.rowT16[q];
        // 双累加器：madd 的 5 拍延迟靠两条独立链掩盖
        __m256i a0 = _mm256_setzero_si256();
        __m256i a1 = _mm256_setzero_si256();
        int i = 0;
        if (t.rowKnown[j] == SampleShape<NPAD>::kN) {
            for (; i + 8 <= SampleShape<NPAD>::kFullEnd; i += 8) {
                const __m256i d0 = _mm256_sub_epi16(
                    _mm256_cvtepu8_epi16(
                        _mm_loadu_si128(reinterpret_cast<const __m128i *>(srcRow + i * 4))),
                    _mm256_loadu_si256(reinterpret_cast<const __m256i *>(t16 + i * 4)));
                const __m256i d1 = _mm256_sub_epi16(
                    _mm256_cvtepu8_epi16(
                        _mm_loadu_si128(reinterpret_cast<const __m128i *>(srcRow + i * 4 + 16))),
                    _mm256_loadu_si256(reinterpret_cast<const __m256i *>(t16 + i * 4 + 16)));
                a0 = _mm256_add_epi32(a0, _mm256_madd_epi16(d0, d0));
                a1 = _mm256_add_epi32(a1, _mm256_madd_epi16(d1, d1));
            }
            for (; i < SampleShape<NPAD>::kFullEnd; i += 4) {
                const __m256i d = _mm256_sub_epi16(
                    _mm256_cvtepu8_epi16(
                        _mm_loadu_si128(reinterpret_cast<const __m128i *>(srcRow + i * 4))),
                    _mm256_loadu_si256(reinterpret_cast<const __m256i *>(t16 + i * 4)));
                a0 = _mm256_add_epi32(a0, _mm256_madd_epi16(d, d));
            }
        }
        // 尾组（含补零伪像素）与部分已知行：known16 = 0 / -1，直接 and 进差值
        for (; i + 4 <= NPAD; i += 4) {
            __m256i d = _mm256_sub_epi16(
                _mm256_cvtepu8_epi16(
                    _mm_loadu_si128(reinterpret_cast<const __m128i *>(srcRow + i * 4))),
                _mm256_loadu_si256(reinterpret_cast<const __m256i *>(t16 + i * 4)));
            d = _mm256_and_si256(
                d, _mm256_loadu_si256(reinterpret_cast<const __m256i *>(k16row + i * 4)));
            a0 = _mm256_add_epi32(a0, _mm256_madd_epi16(d, d));
        }
        const __m256i racc = _mm256_add_epi32(a0, a1);
        __m128i h = _mm_add_epi32(_mm256_castsi256_si128(racc),
                                  _mm256_extracti128_si256(racc, 1));
        h = _mm_add_epi32(h, _mm_srli_si128(h, 8));
        sum += _mm_cvtsi128_si32(_mm_add_epi32(h, _mm_srli_si128(h, 4)));
        if (sum >= th)
            return -1;
    }
    return sum;
}
#endif

// 内核包装：让搜索循环按 ISA + 组数各实例化一份（见 sampleSearchT）。
template <int NPAD>
struct SampleMseSse2 {
    AI_FORCE_INLINE int operator()(const SampleTmpl &t, const quint8 *srcBase,
                                   qint64 thresh) const
    {
        return sampleMseSumAt<NPAD>(e, t, srcBase, thresh);
    }
    const SampleEng &e;
};

#if AI_HAS_AVX2
template <int NPAD>
struct SampleMseAvx2 {
    AI_AVX2_INLINE int operator()(const SampleTmpl &t, const quint8 *srcBase,
                                  qint64 thresh) const
    {
        return sampleMseSumAvx2<NPAD>(t, srcBase, thresh);
    }
};
#endif

// 运行期组数的入口：rematch 与 sampleMseAt 的半径不固定，按 t.nPad 分派。
AI_FORCE_INLINE int sampleMseSumAny(const SampleEng &e, const SampleTmpl &t, const quint8 *base,
                                    qint64 thresh)
{
    if (t.nPad >= 16)
        return sampleMseSumAt<16>(e, t, base, thresh);
    if (t.nPad >= 8)
        return sampleMseSumAt<8>(e, t, base, thresh);
    return sampleMseSumAt<4>(e, t, base, thresh);
}

// 候选中心 (cx, cy) 的 MSE（有符号整数除法 = 原版 `idiv`）。
inline int sampleMseAt(const SampleEng &e, const SampleTmpl &t, int cx, int cy)
{
    const quint8 *base = e.img.data() + ptrdiff_t(cy - t.r + kSamplePad) * e.imgStride
                         + ptrdiff_t(cx - t.r + kSamplePad) * 4;
    const int s = sampleMseSumAny(e, t, base, qint64(1) << 62);
    return s / t.cnt;
}

// FUN_10007410 —— 凸包简化（最大斜率跳跃法）+ 沿边线性插值；递归见 sampleD90。
void sampleD90(SampleEng &e, int x0, int y0);

bool sampleEdgeFill(SampleEng &e, SampleRegion &R)
{
    const int n = int(R.pts.size());
    if (n < 3)
        return false;

    // FUN_1000a020：按 (x, y) 升序。等键的点完全同值，所以用 libstdc++ 的
    // `std::sort` 与原版 MSVC 版结果一致（不可区分）。
    std::vector<SamplePt> pts = R.pts;
    std::sort(pts.begin(), pts.end(), [](const SamplePt &a, const SamplePt &b) {
        return a.x != b.x ? a.x < b.x : a.y < b.y;
    });

    std::vector<SamplePt> hull;
    hull.push_back(pts[0]);
    const int last = n - 1;
    int esi = 0;
    if (last > 0) {
        while (esi < last && pts[size_t(esi)].x == pts[size_t(esi + 1)].x)
            ++esi;
        if (esi != 0)
            hull.push_back(pts[size_t(esi)]);
        long guard = 0;
        while (esi < last) {
            // 原版无此守卫；下面若一个候选都没命中就会原地打转（Python 模型会抛
            if (++guard > 4L * n)
                break;
            double best = -1e18;
            int bidx = 0;
            for (int i = esi + 1; i < n; ++i) {
                if (i >= last || pts[size_t(i)].x != pts[size_t(i + 1)].x) {
                    const double s = double(pts[size_t(i)].y - pts[size_t(esi)].y)
                                     / double(pts[size_t(i)].x - pts[size_t(esi)].x);
                    if (s > best) {
                        best = s;
                        bidx = i;
                    }
                }
            }
            esi = bidx;
            const size_t c = hull.size();
            if (c >= 3u && pts[size_t(bidx)].y == hull[c - 1].y
                && pts[size_t(bidx)].y == hull[c - 2].y)
                hull[c - 1] = pts[size_t(bidx)];
            else
                hull.push_back(pts[size_t(bidx)]);
        }
        while (esi > 0 && pts[size_t(esi)].x == pts[size_t(esi - 1)].x)
            --esi;
        if (esi != last)
            hull.push_back(pts[size_t(esi)]);
    }
    long guard = 0;
    while (esi > 0) {
        if (++guard > 4L * n)
            break;
        double best = -1e18;
        int bidx = 0;
        for (int i = esi - 1; i >= 0; --i) {
            if (i <= 0 || pts[size_t(i)].x != pts[size_t(i - 1)].x) {
                const double s = double(pts[size_t(i)].y - pts[size_t(esi)].y)
                                 / double(pts[size_t(i)].x - pts[size_t(esi)].x);
                if (s > best) {
                    best = s;
                    bidx = i;
                }
            }
        }
        esi = bidx;
        const size_t c = hull.size();
        if (c >= 3u && pts[size_t(bidx)].y == hull[c - 1].y
            && pts[size_t(bidx)].y == hull[c - 2].y)
            hull[c - 1] = pts[size_t(bidx)];
        else
            hull.push_back(pts[size_t(bidx)]);
    }
    if (hull.size() < 4u)
        return false;

    // ⚠️ fx/fy/stepx/stepy 必须 float32（原版 cvttss2si 截断口径），换 double 取样点会偏移一格。
    R.pts.clear();
    for (size_t k = 1; k < hull.size(); ++k) {
        const int hx0 = hull[k - 1].x, hy0 = hull[k - 1].y;
        const int hx1 = hull[k].x, hy1 = hull[k].y;
        const int dy = hy1 - hy0;
        const int dx = hx1 - hx0;
        const int ln = std::max(std::abs(dy), std::abs(dx));
        if (ln <= 0)
            return true;   // 原版这里会除零；正常路径不会到
        const float stepx = float(dx) / float(ln);
        const float stepy = float(dy) / float(ln);
        quint8 ca[4], cb[4];
        std::memcpy(ca, samplePx(e, hx0, hy0), 4);
        std::memcpy(cb, samplePx(e, hx1, hy1), 4);
        float fx = float(hx0);
        float fy = float(hy0);
        int t = 0;
        int h2 = ln;
        while (t <= ln) {
            const int x = int(fx);
            const int y = int(fy);
            int st = sampleSt(e, x, y);
            if ((st & 0xE0) == 0 && (st & 0x0F) == 7) {
                sampleD90(e, x, y);      // 递归 FUN_10006d90（完整；会改状态/图像/区域表）
                st = sampleSt(e, x, y);
            }
            if ((st & 0x50) == 0x40) {
                quint8 p[4];
                for (int c = 0; c < 4; ++c)
                    p[c] = quint8((int(cb[c]) * t + int(ca[c]) * h2) / ln);
                std::memcpy(samplePx(e, x, y), p, 4);
                sampleSset(e, x, y, sampleSt(e, x, y) | 0x30);
            }
            R.pts.push_back(SamplePt { x, y });
            fx = fx + stepx;
            fy = fy + stepy;
            --h2;
            ++t;
        }
    }
    return true;
}

// FUN_10006980 —— 为洞像素新建区域记录（8 邻域已知均值；不满足返回 -1）。
int sampleRegionNew(SampleEng &e, int x, int y)
{
    if ((sampleSt(e, x, y) & 0x60) != 0x40)
        return -1;
    int sums[4] = { 0, 0, 0, 0 };
    int hits = 0;
    for (int d = 0; d < 8; ++d) {
        const int nx = x + kDir[d][0];
        const int ny = y + kDir[d][1];
        const int s = sampleSt(e, nx, ny);
        if ((s & 0xC0) == 0 || (s & 0x10) != 0) {
            const quint8 *p = samplePx(e, nx, ny);
            for (int c = 0; c < 4; ++c)
                sums[c] += p[c];
            ++hits;
        }
    }
    if (hits == 0)
        return -1;
    quint32 mean = 0;
    for (int c = 0; c < 4; ++c)
        mean |= quint32(sums[c] / hits) << (8 * c);

    const int idx = e.nreg;
    SampleRec rec;
    rec.x = x;
    rec.y = y;
    rec.hits = hits;
    rec.color = mean;
    rec.ref1 = mean;
    rec.ref2 = mean;
    if (idx < int(e.regions.size()))
        e.regions[size_t(idx)] = rec;   // 覆盖陈旧记录（原版固定缓冲的语义）
    else
        e.regions.push_back(rec);
    ++e.nreg;
    sampleSset(e, x, y, sampleSt(e, x, y) | 0x20);
    return idx;
}

// FUN_100079f0 —— 行 run → 区域表
void sampleRowRun(SampleEng &e, int x0, int x1, int y)
{
    bool openRun = false;
    int start = 0;
    for (int x = x0; x <= x1 + 1; ++x) {
        const int s = sampleSt(e, x, y);   // ⚠️ x = x1+1 也读（落在 padding 上），与原版一致
        if ((s & 0x50) == 0x40 && x <= x1) {
            if (!openRun) {
                openRun = true;
                start = x;
            }
        } else if (openRun) {
            const int ln = x - start;
            openRun = false;
            const int i3 = sampleRegionNew(e, start, y);
            int last = i3;
            if (ln > 1)
                last = sampleRegionNew(e, x - 1, y);
            if (i3 < 0)
                return;   // 原版这里会越界；参考用例不可达
            e.regions[size_t(i3)].lenA = ln;
            for (int k = start; k < x - 1; ++k)
                sampleIset(e, k, y, i3);
            sampleIset(e, x - 1, y, last);
            e.regions[size_t(i3)].ref1 = e.regions[size_t(sampleRegIdx(e, last))].color;
        }
    }
}

// FUN_10007b60 —— 列 run → 区域表（与行 run 并查集式联动）
void sampleColRun(SampleEng &e, int y0, int y1, int x)
{
    bool openRun = false;
    int start = 0;
    for (int y = y0;; ++y) {
        if (y1 + 1 < y)
            return;
        const int s = sampleSt(e, x, y);
        if ((s & 0x50) == 0x40 && y <= y1) {
            if (!openRun) {
                openRun = true;
                start = y;
            }
        } else if (openRun) {
            const int ln = y - start;
            const int i8 = sampleRegIdx(e, sampleIget(e, x, start));
            const int i4 = sampleRegionNew(e, x, start);
            const int i5 = sampleRegionNew(e, x, y - 1);
            if (i4 < 0) {
                e.regions[size_t(i8)].lenB = ln;
                if (i5 >= 0) {
                    e.regions[size_t(i8)].ref2 = e.regions[size_t(i5)].color;
                } else {
                    const int i7 = sampleRegIdx(e, sampleIget(e, x, y - 1));
                    e.regions[size_t(i8)].ref2 = e.regions[size_t(i7)].color;
                }
            } else {
                if (start == 0 || start == e.h - 1)
                    sampleIset(e, x, start, i4);
                e.regions[size_t(i4)].lenB = ln;
                if (i5 < 0) {
                    const int i7 = sampleRegIdx(e, sampleIget(e, x, y - 1));
                    e.regions[size_t(i4)].ref2 = e.regions[size_t(i7)].color;
                } else {
                    e.regions[size_t(i5)].lenB = -ln;
                    e.regions[size_t(i4)].ref2 = e.regions[size_t(i5)].color;
                    if (y == e.h)
                        sampleIset(e, x, y - 1, i5);
                }
            }
            openRun = false;
        }
    }
}

// FUN_100046a0 —— 四点双线性填充（读像素里暂存的区域下标，加权混合写回）。
void sampleFillRegions(SampleEng &e)
{
    if (e.nreg == 0)
        return;
    for (int ri = 0; ri < e.nreg; ++ri) {
        SampleRec &rec = e.regions[size_t(ri)];
        const int x = rec.x;
        const int y = rec.y;
        if ((sampleSt(e, x, y) & 0x10) != 0)
            continue;
        const int hh = rec.lenB;   // ⚠️ 只读一次（循环里别的记录可能改它）
        if (y + hh == e.h) {
            const int idx = sampleClampReg(e, sampleIget(e, x, y + hh - 1));
            rec.ref2 = e.regions[size_t(idx)].color;
        }
        for (int i = 0; i < hh; ++i) {
            if ((sampleSt(e, x, y + i) & 0x10) != 0)
                continue;
            const SampleRec &T = e.regions[size_t(sampleRegIdx(e, sampleIget(e, x, y + i)))];
            const double f10a = double((x - T.x) + 1);
            const double f9a = double(i + 1);
            const double f8a = double(hh - i);
            double f12 = (double(T.lenA) - f10a) + 1.0;
            double f11 = f9a * f10a * f8a;
            double f10 = f12 * f10a;
            f12 = f9a * f12 * f8a;
            double f9 = f10 * f9a;
            f10 = f10 * f8a;
            const double f8 = f11 + f12 + f10 + f9;
            // 原版在这里会除零（Python 模型会抛 ZeroDivisionError）；参考用例不可达。
            if (f8 == 0.0)
                continue;
            quint8 out[4];
            for (int c = 0; c < 4; ++c) {
                const double v = (double((T.ref1 >> (8 * c)) & 0xFFu) * f11
                                  + double((T.color >> (8 * c)) & 0xFFu) * f12
                                  + double((rec.color >> (8 * c)) & 0xFFu) * f10
                                  + double((rec.ref2 >> (8 * c)) & 0xFFu) * f9) / f8;
                out[c] = quint8(int(v) & 0xFF);
            }
            std::memcpy(samplePx(e, x, y + i), out, 4);
            sampleSset(e, x, y + i, sampleSt(e, x, y + i) | 0x10);
        }
    }
}

// FUN_10006d90 前半段 —— 区域生长（吸收层级 7 未访问像素，4 通道平方差 < 0x30；
std::vector<SampleRegion> sampleGrow(SampleEng &e, int x0, int y0)
{
    std::vector<SampleRegion> out;
    int x = x0;
    int y = y0;
    while ((sampleSt(e, x, y) & 0xE0) == 0) {
        SampleRegion R;
        R.minx = R.miny = std::numeric_limits<int>::max();
        R.maxx = R.maxy = std::numeric_limits<int>::min();
        {
            const quint8 *sp = samplePx(e, x, y);
            for (int c = 0; c < 4; ++c) {
                R.sum[c] = sp[c];
                R.color[c] = sp[c];
            }
        }
        R.pts.push_back(SamplePt { x, y });
        sampleSset(e, x, y, sampleSt(e, x, y) | 0x20);
        int count = 1;
        int lastx = -1;
        int lasty = -1;
        for (int i = 0; i < count; ++i) {
            const int cx = R.pts[size_t(i)].x;
            const int cy = R.pts[size_t(i)].y;
            quint8 cp[4];
            std::memcpy(cp, samplePx(e, cx, cy), 4);
            for (int d = 0; d < 8; ++d) {
                const int nx = cx + kDir[d][0];
                const int ny = cy + kDir[d][1];
                const int st = sampleSt(e, nx, ny);
                if ((st & 0xE0) == 0 && (st & 0x0F) == 7) {
                    lastx = nx;
                    lasty = ny;
                    const quint8 *nb = samplePx(e, nx, ny);
                    int dd = 0;
                    for (int c = 0; c < 4; ++c) {
                        const int t = int(nb[c]) - int(cp[c]);
                        dd += t * t;
                    }
                    if (dd < 0x30) {
                        for (int c = 0; c < 4; ++c)
                            R.sum[c] += nb[c];
                        ++count;
                        for (int c = 0; c < 4; ++c)
                            R.color[c] = (R.sum[c] / count) & 0xFF;
                        sampleSset(e, nx, ny, st | 0x20);
                        R.pts.push_back(SamplePt { nx, ny });
                        if (ny < R.miny)
                            R.miny = ny;
                        else if (ny > R.maxy)
                            R.maxy = ny;
                        if (nx < R.minx)
                            R.minx = nx;
                        else if (nx > R.maxx)
                            R.maxx = nx;
                    }
                }
            }
        }
        if (count >= 5)
            out.push_back(std::move(R));
        if (lastx < 1 || lasty < 1)
            break;
        x = lastx;
        y = lasty;
    }
    return out;
}

// FUN_10006d90 后半段：点序列 →（按 y,x）行 run →（按 x,y）列 run
void sampleRuns(SampleEng &e, const SampleRegion &R)
{
    const int n = int(R.pts.size());
    if (n < 2)
        return;

    std::vector<SamplePt> pts = R.pts;   // FUN_1000a220：按 (y, x) 升序
    std::sort(pts.begin(), pts.end(), [](const SamplePt &a, const SamplePt &b) {
        return a.y != b.y ? a.y < b.y : a.x < b.x;
    });
    for (int k = 0; k < n - 1;) {
        const int xs = pts[size_t(k)].x;
        int j = k;
        while (j < n - 1 && pts[size_t(j + 1)].y == pts[size_t(j)].y)
            ++j;
        sampleRowRun(e, xs, pts[size_t(j)].x, pts[size_t(j)].y);
        k = j + 1;
    }

    pts = R.pts;                     // FUN_1000a020：按 (x, y) 升序
    std::sort(pts.begin(), pts.end(), [](const SamplePt &a, const SamplePt &b) {
        return a.x != b.x ? a.x < b.x : a.y < b.y;
    });
    for (int k = 0; k < n - 1;) {
        const int ys = pts[size_t(k)].y;
        int j = k;
        while (j < n - 1 && pts[size_t(j + 1)].x == pts[size_t(j)].x)
            ++j;
        sampleColRun(e, ys, pts[size_t(j)].y, pts[size_t(j)].x);
        k = j + 1;
    }
}

// FUN_10006d90 —— 完整
void sampleD90(SampleEng &e, int x0, int y0)
{
    std::vector<SampleRegion> regs = sampleGrow(e, x0, y0);
    e.nreg = 0;
    for (size_t i = 0; i < regs.size();) {
        if (regs[i].boxW() > 1 && regs[i].boxH() > 1) {
            if (sampleEdgeFill(e, regs[i]))
                sampleRuns(e, regs[i]);
            regs.erase(regs.begin() + ptrdiff_t(i));
            continue;
        }
        ++i;
    }
    if (e.nreg)
        sampleFillRegions(e);
}

// FUN_10003570 / FUN_1000b020 —— 矩形相交 / 并集
bool sampleRectHit(const SampleBox &a, const SampleBox &b)
{
    if (a.x1 == a.x0 - 1 && a.y1 == a.y0 - 1)
        return false;
    if (b.x1 == b.x0 - 1 && b.y1 == b.y0 - 1)
        return false;
    const int x0 = std::max(std::min(a.x0, a.x1), std::min(b.x0, b.x1));
    const int x1 = std::min(std::max(a.x0, a.x1), std::max(b.x0, b.x1));
    const int y0 = std::max(std::min(a.y0, a.y1), std::min(b.y0, b.y1));
    const int y1 = std::min(std::max(a.y0, a.y1), std::max(b.y0, b.y1));
    return x0 <= x1 && y0 <= y1;
}

SampleBox sampleRectUnion(const SampleBox &a, const SampleBox &b)
{
    if (a.x1 == a.x0 - 1 && a.y1 == a.y0 - 1)
        return b;
    if (b.x1 == b.x0 - 1 && b.y1 == b.y0 - 1)
        return a;
    return SampleBox { std::min(a.x0, b.x0), std::min(a.y0, b.y0),
                   std::max(a.x1, b.x1), std::max(a.y1, b.y1) };
}

// FUN_1000c710 —— job 矩形合并（外扩 1px 反复吃掉相交邻居直到收敛）
bool sampleC710(SampleEng &e, const std::vector<SampleJob> &jobs)
{
    if (!e.flag71)
        return e.r2.x1 >= e.r2.x0 && e.r2.y1 >= e.r2.y0;
    e.flag71 = 0;
    e.v84.clear();
    e.v90.clear();
    e.r2 = SampleBox();
    if (jobs.empty())
        return true;
    for (const SampleJob &job : jobs) {
        if (job.flag < 0)
            continue;
        e.v84.push_back(job.box);
    }
    // 归并：反复用「外扩 1 像素」的矩形去吃掉相交的邻居，直到不再变化。
    for (;;) {
        bool changed = false;
        for (size_t i = 0; i < e.v84.size(); ++i) {
            SampleBox box { e.v84[i].x0 - 1, e.v84[i].y0 - 1,
                        e.v84[i].x1 + 1, e.v84[i].y1 + 1 };
            for (size_t j = i + 1; j < e.v84.size();) {
                if (sampleRectHit(box, e.v84[j])) {
                    box = sampleRectUnion(box, e.v84[j]);
                    e.v84[i] = box;
                    e.v84.erase(e.v84.begin() + ptrdiff_t(j));
                    changed = true;
                } else {
                    ++j;
                }
            }
        }
        if (!changed)
            break;
    }
    if (e.v84.empty())
        return false;
    e.r2 = e.v84[0];
    e.v90.assign(e.v84.begin() + 1, e.v84.end());
    e.v84.resize(1);
    return true;
}

// FUN_100082a0 —— 生成一个边界候选 rect。
// ⚠️ 状态写入是 `s | 0x20`（保留低 4 位），不是 `(s & 0x60) | 0x20` —— 合成阶段两者不同。
bool sampleB82a0(SampleEng &e, int x, int y, int lvl)
{
    const int b = sampleSt(e, x, y);
    if ((b & 0x60) != 0x40 || (b & 0xF) == lvl)
        return false;
    int sums[4] = { 0, 0, 0, 0 };
    quint8 pix[8][4];
    int n = 0;
    for (int d = 0; d < 8; ++d) {
        const int nx = x + kDir[d][0];
        const int ny = y + kDir[d][1];
        const int s = sampleSt(e, nx, ny);
        if ((s & 0xC0) == 0 || (s & 0xF) != 0) {
            const quint8 *p = samplePx(e, nx, ny);
            for (int c = 0; c < 4; ++c) {
                pix[n][c] = p[c];
                sums[c] += p[c];
            }
            ++n;
        }
    }
    if (n == 0)
        return false;
    int mean[4];
    for (int c = 0; c < 4; ++c)
        mean[c] = sums[c] / n;
    int var = 0;
    // 原版先把原始 4 字节存进临时数组再算（避免重读被改的像素）
    for (int k = 0; k < n; ++k)
        for (int c = 0; c < 4; ++c) {
            const int t = int(pix[k][c]) - mean[c];
            var += t * t;
        }
    sampleSset(e, x, y, b | 0x20);
    e.rects.push_back(SampleRect { x, y, var + 1, 0, 0 });
    return true;
}

// FUN_10007d70 —— 准备
int samplePrep(SampleEng &e, const std::vector<SampleJob> &jobs)
{
    e.rects.clear();
    e.seeds.clear();
    e.spans.clear();
    if (!sampleC710(e, jobs))
        return 0;

    {
        const std::vector<SampleBox> v90 = e.v90;
        for (const SampleBox &r : v90) {
            for (int y = r.y0; y <= r.y1; ++y)
                for (int x = r.x0; x <= r.x1; ++x)
                    sampleSset(e, x, y, 0x40);
            for (int y = r.y0; y <= r.y1; ++y) {
                sampleB82a0(e, r.x0, y, 0xF);
                sampleB82a0(e, r.x1, y, 0xF);
            }
        }
    }

    {
        const std::vector<SampleBox> v84 = e.v84;
        for (const SampleBox &r : v84) {
            bool pushedSeed = false;
            for (int y = r.y0; y <= r.y1; ++y) {
                bool runOpen = false;
                int runStart = 0;
                for (int x = r.x0; x <= r.x1 + 1; ++x) {
                    const bool end = (x > r.x1) || (sampleSt(e, x, y) == 0);
                    if (end) {
                        if (runOpen) {
                            const int xs = runStart;
                            runOpen = false;
                            if (x > xs)
                                for (int k = xs; k < x; ++k)
                                    sampleSset(e, k, y, 0x40);
                            e.spans.push_back(SampleBox { xs, y, x - 1, y });
                            if (!pushedSeed) {
                                for (int d = 0; d < 8; ++d) {
                                    const int nx = xs + kDir[d][0];
                                    const int ny = y + kDir[d][1];
                                    if (sampleSt(e, nx, ny) == 0) {
                                        e.seeds.push_back(SamplePt { nx, ny });
                                        pushedSeed = true;
                                        break;
                                    }
                                }
                            }
                        }
                    } else if (!runOpen) {
                        runOpen = true;
                        runStart = x;
                    }
                }
            }
        }
    }

    {
        const std::vector<SampleBox> spans = e.spans;
        for (const SampleBox &sp : spans) {
            const int xs = sp.x0;
            const int y = sp.y0;
            const int xe = sp.x1;
            sampleB82a0(e, xs, y, 0xF);
            sampleB82a0(e, xe, y, 0xF);
            bool known = false;
            const int qx[4] = { xs, xe, xs, xe };
            const int qy[4] = { y - 1, y - 1, y + 1, y + 1 };
            for (int k = 0; k < 4; ++k) {
                const int s = sampleSt(e, qx[k], qy[k]);
                if ((s & 0xC0) == 0 || (s & 0xF) != 0) {
                    known = true;
                    break;
                }
            }
            if (known)
                for (int x = xs; x <= xe; ++x)
                    sampleB82a0(e, x, y, 0xF);
        }
    }
    return int(e.rects.size());
}

// FUN_100087a0 —— 7 层环形外扩 + safe 矩形
void sampleFlood(SampleEng &e)
{
    const int nrect = int(e.rects.size());
    const int cap = nrect * 2 + 0x38;
    std::vector<SamplePt> ring(static_cast<std::size_t>(cap));
    int cnt = 0;
    for (const SampleRect &r : e.rects) {
        const int x = r.x;
        const int y = r.y;
        sampleSset(e, x, y, sampleSt(e, x, y) & 0xDF);
        for (int d = 0; d < 8; ++d) {
            const int nx = x + kDir[d][0];
            const int ny = y + kDir[d][1];
            if ((sampleSt(e, nx, ny) & 0xCF) == 0) {
                ring[size_t(cnt % cap)] = SamplePt { nx, ny };
                ++cnt;
                sampleSset(e, nx, ny, sampleSt(e, nx, ny) | 7);
            }
        }
    }
    for (int i = 0; i < cnt; ++i) {
        const SamplePt p = ring[size_t(i % cap)];
        const int lvl = (sampleSt(e, p.x, p.y) & 0xF) - 1;
        for (int d = 0; d < 8; ++d) {
            const int nx = p.x + kDir[d][0];
            const int ny = p.y + kDir[d][1];
            if ((sampleSt(e, nx, ny) & 0xCF) == 0) {
                if (lvl > 1) {
                    ring[size_t(cnt % cap)] = SamplePt { nx, ny };
                    ++cnt;
                }
                sampleSset(e, nx, ny, sampleSt(e, nx, ny) | lvl);
            }
        }
    }

    const int w = e.w;
    const int h = e.h;
    const SampleBox r2 = e.r2;
    const bool wideEnough = (w - 0xF) >= 0;
    const bool tallEnough = (h - 0xF) >= 0;
    const int lox = wideEnough ? 7 : w - 9;
    const int hix = wideEnough ? w - 9 : 7;
    const int loy = tallEnough ? 7 : h - 9;
    const int hiy = tallEnough ? h - 9 : 7;
    const int ax0 = std::max(lox, r2.x0 - 0x32);
    const int ay0 = std::max(loy, r2.y0 - 0x32);
    const int ax1 = std::min(hix, r2.x1 + 0x32);
    const int ay1 = std::min(hiy, r2.y1 + 0x32);
    e.safe = (ax0 <= ax1 && ay0 <= ay1) ? SampleBox { ax0, ay0, ax1, ay1 } : SampleBox();
    const int nx0 = std::max(0, r2.x0 - 7);
    const int ny0 = std::max(0, r2.y0 - 7);
    const int nx1 = std::min(w - 1, r2.x1 + 7);
    const int ny1 = std::min(h - 1, r2.y1 + 7);
    e.r2 = (nx0 <= nx1 && ny0 <= ny1) ? SampleBox { nx0, ny0, nx1, ny1 } : SampleBox();
}

// FUN_100095d0 —— 搜索最佳匹配位置：safe1 内 ±0x32 窗口栅格扫 + 随机采样。
// 按 MSE 内核类型实例化两份（SSE2 / AVX2），循环体只有一份源码。
template <class Mse>
int sampleSearchT(SampleEng &e, SampleRect &rect, const Mse &mse)
{
    const int r = e.r;
    const int ex = rect.x + rect.dx;
    const int ey = rect.y + rect.dy;
    const int x0 = std::max(ex - 0x32, e.safe.x0);
    const int x1 = std::min(ex + 0x32, e.safe.x1);
    const int y0 = std::max(ey - 0x32, e.safe.y0);
    const int y1 = std::min(ey + 0x32, e.safe.y1);

    SampleTmpl t;
    sampleTmplBuild(e, t, rect.x, rect.y, r);
    if (t.cnt == 0)
        return 0x7FFFFFFF;

    int best = 0x7FFFFFFF;
    // 提前放弃阈值：原版的两条短路语义在此完全保留 ——
    //   短路① `c <= best` 才更新 ⇒ c ≥ best+1 的位置不影响结果；
    //   短路② `c < 0x11` 才提前 return ⇒ c ≥ 0x11 的位置不触发。
    // 被放弃的候选必然 c ≥ max(best+1, 0x11)，两条路都走不到。
    // 阈值只在 best 变化时重算（cnt 对整个模板恒定），不进内层循环。
    qint64 abortThresh = qint64(1) << 62;
    if (y0 <= y1) {
        const quint8 *imgData = e.img.data();
        const int span = x1 - x0 + 1;
        const int off0 = (x0 - r + kSamplePad) * 4;
        // st 过滤分支不可预测（161M 次、通过率 58%），先用无分支压实把通过的位置
        // 收集成偏移列表，MSE 循环里就只剩一次早退分支。
        qint32 xoff[128];
        for (int y = y0; y <= y1; ++y) {
            const quint8 *stRow = e.st.data() + size_t(e.stOff + y * e.stStride + x0);
            int nx = 0;
            int off = off0;
            for (int i = 0; i < span; ++i, off += 4) {
                xoff[nx] = off;
                nx += ((stRow[i] & 0xCF) == 0);
            }
            const quint8 *rowBase = imgData + ptrdiff_t(y - r + kSamplePad) * e.imgStride;
            for (int k = 0; k < nx; ++k) {
                const int s = mse(t, rowBase + xoff[k], abortThresh);
                if (s < 0)
                    continue;
                const int c = s / t.cnt;
                if (c <= best) {
                    best = c;
                    rect.dx = int(xoff[k] >> 2) + r - kSamplePad;
                    rect.dy = y;
                    abortThresh = qint64(std::max(best + 1, 0x11)) * t.cnt;
                }
                if (c < 0x11)
                    return c;
            }
        }
        if (best < 0x81)
            return best;
    }

    const int sw = e.safe.x1 - e.safe.x0 + 1;
    const int sh = e.safe.y1 - e.safe.y0 + 1;
    const int cnt2 = (sh / 7) * (sw / 7);
    if (cnt2 < 1)
        return best;
    for (int i = 0; i < cnt2; ++i) {
        const int x = int((qint64(e.rng.next()) * sw) >> 15) + e.safe.x0;
        const int y = int((qint64(e.rng.next()) * sh) >> 15) + e.safe.y0;
        if ((sampleSt(e, x, y) & 0xCF) == 0) {
            const quint8 *base = e.img.data() + ptrdiff_t(y - r + kSamplePad) * e.imgStride
                                 + ptrdiff_t(x - r + kSamplePad) * 4;
            const int s = mse(t, base, abortThresh);
            if (s < 0)
                    continue;
            const int d = s / t.cnt;
            if (d <= best) {
                rect.dy = y;
                rect.dx = x;
                best = d;
                abortThresh = qint64(std::max(best + 1, 0x11)) * t.cnt;
            }
            if (d < 0x11)
                return d;
        }
    }
    return best;
}

template <int NPAD>
int sampleSearchSse2(SampleEng &e, SampleRect &rect)
{
    return sampleSearchT(e, rect, SampleMseSse2<NPAD> { e });
}

#if AI_HAS_AVX2
// 特化必须按 avx2 编译，否则 GCC 拒绝把 AVX2 内核内联进来（target 不匹配）。
#pragma GCC push_options
#pragma GCC target("avx2")
template int sampleSearchT<SampleMseAvx2<16>>(SampleEng &, SampleRect &,
                                             const SampleMseAvx2<16> &);
template int sampleSearchT<SampleMseAvx2<8>>(SampleEng &, SampleRect &,
                                            const SampleMseAvx2<8> &);
template int sampleSearchT<SampleMseAvx2<4>>(SampleEng &, SampleRect &,
                                            const SampleMseAvx2<4> &);
#pragma GCC pop_options

template <int NPAD>
int sampleSearchAvx2(SampleEng &e, SampleRect &rect)
{
    return sampleSearchT(e, rect, SampleMseAvx2<NPAD> {});
}
#endif

// nPad 只可能是 16/8/4（半径 7/3/1），按它分派一次，内核与组循环就都是编译期常量。
int sampleSearch(SampleEng &e, SampleRect &rect)
{
    const int nPad = (2 * e.r + 4) & ~3;
#if AI_HAS_AVX2
    static const bool avx2 = __builtin_cpu_supports("avx2");
    if (avx2) {
        if (nPad >= 16)
            return sampleSearchAvx2<16>(e, rect);
        if (nPad >= 8)
            return sampleSearchAvx2<8>(e, rect);
        return sampleSearchAvx2<4>(e, rect);
    }
#endif
    if (nPad >= 16)
        return sampleSearchSse2<16>(e, rect);
    if (nPad >= 8)
        return sampleSearchSse2<8>(e, rect);
    return sampleSearchSse2<4>(e, rect);
}

// FUN_100097f0 —— 整块复制候选到 rect（只写「洞且层级 != r」的像素）。
void sampleBlit(SampleEng &e, const SampleRect &rect, int srcx, int srcy)
{
    const int r = e.r;
    if (rect.x - r < 0 || rect.x + r >= e.w || rect.y - r < 0 || rect.y + r >= e.h
        || srcx - r < 0 || srcx + r >= e.w || srcy - r < 0 || srcy + r >= e.h)
        return;
    for (int j = -r; j <= r; ++j) {
        const int dy = rect.y + j;
        const int sy = srcy + j;
        for (int i = -r; i <= r; ++i) {
            const int dx = rect.x + i;
            const int sx = srcx + i;
            const int k = e.stOff + dy * e.stStride + dx;
            const int b = e.st[size_t(k)];
            if ((b & 0x40) != 0 && (b & 0xF) != r) {
                std::memcpy(samplePx(e, dx, dy), samplePx(e, sx, sy), 4);
                e.st[size_t(k)] = quint8((b & 0xF0) | r);
            }
        }
    }
}

// FUN_100098e0 —— 位移传播：把 i0 的位移试套到其后每个 rect（safe1 内 + MSE < 0x80 才 blit）。
void sampleRematch(SampleEng &e, int i0)
{
    const int r = e.r;
    const int dx = e.rects[size_t(i0)].dx;
    const int dy = e.rects[size_t(i0)].dy;
    const int xlim = e.w - r - 2;
    const int ylim = e.h - r - 2;
    size_t n = e.rects.size();
    for (size_t k = size_t(i0); k < n; ++k) {
        SampleRect &rc = e.rects[k];
        const int tx = rc.x + dx;
        const int ty = rc.y + dy;
        if (r <= rc.x && rc.x <= xlim && r <= rc.y && rc.y <= ylim
            && e.safe.x0 <= tx && tx <= e.safe.x1
            && e.safe.y0 <= ty && ty <= e.safe.y1) {
            const int b = sampleSt(e, rc.x, rc.y);
            if ((b & 0x40) != 0 && (b & 0xF) != r && (sampleSt(e, tx, ty) & 0xCF) == 0) {
                SampleTmpl t;
                sampleTmplBuild(e, t, rc.x, rc.y, r);
                // 阈值 = 0x80*cnt：被放弃 ⟺ MSE ≥ 0x80 ⟺ 原判据 `mse < 0x80` 为假，语义不变
                const quint8 *base = e.img.data() + ptrdiff_t(ty - r + kSamplePad) * e.imgStride
                                     + ptrdiff_t(tx - r + kSamplePad) * 4;
                if (t.cnt != 0 && sampleMseSumAny(e, t, base, qint64(0x80) * t.cnt) >= 0) {
                    sampleBlit(e, rc, tx, ty);
                    rc.dx = dx;
                    rc.dy = dy;
                    rc.key = 0;
                }
            }
        }
        n = e.rects.size();
    }
}

void sampleEdgeRing(SampleEng &e, int x, int y, int r, int dx, int dy)
{
    for (int j = -r; j < r; ++j) {
        if (sampleB82a0(e, x - r - 1, y + j, r)) {
            e.rects.back().dx = dx;
            e.rects.back().dy = dy;
        }
        if (sampleB82a0(e, x + r + 1, y + j, r)) {
            e.rects.back().dx = dx;
            e.rects.back().dy = dy;
        }
    }
    for (int j = -r; j < r; ++j) {
        if (sampleB82a0(e, x + j, y - r - 1, r)) {
            e.rects.back().dx = dx;
            e.rects.back().dy = dy;
        }
        if (sampleB82a0(e, x + j, y + r + 1, r)) {
            e.rects.back().dx = dx;
            e.rects.back().dy = dy;
        }
    }
}

// FUN_10009030 —— 由粗到细合成主循环：半径 7→3→1，每轮排序→搜索→blit→位移传播→边缘环。
void sampleSynth(SampleEng &e)
{
    int radius = 7;
    while (radius > 0) {
        e.r = radius;
        const size_t n0 = e.rects.size();
        const int xmax = e.w - radius - 2;
        const int ymax = e.h - radius - 2;
        size_t idx = 0;
        if (n0 != 0) {
            for (;;) {
                const int total = int(e.rects.size());
                awSort(e.rects.data() + idx, 0, total - int(idx),
                       total - int(idx), KeyDescLess());
                const size_t n1 = e.rects.size();
                for (size_t k = idx; k < e.rects.size(); ++k) {
                    SampleRect &rc = e.rects[k];
                    const int st = sampleSt(e, rc.x, rc.y);
                    if (radius <= rc.x && rc.x <= xmax && radius <= rc.y
                        && rc.y <= ymax && (st & 0x40) != 0
                        && (st & 0xF) != radius) {
                        if (sampleSearch(e, rc) < 0x7FFFFFFF) {
                            rc.key = 0;
                            sampleBlit(e, rc, rc.dx, rc.dy);
                            rc.dx -= rc.x;
                            rc.dy -= rc.y;
                            sampleRematch(e, int(k));
                        }
                    }
                }
                if (idx < n1) {
                    for (size_t c = idx; c < n1; ++c) {
                        // ⚠️ 必须**值拷贝**：sampleEdgeRing 会 push_back，引用会失效。
                        const SampleRect rc = e.rects[c];
                        if (rc.key == 0)
                            sampleEdgeRing(e, rc.x, rc.y, radius, rc.dx, rc.dy);
                    }
                }
                idx = n1;
                if (!(n1 < e.rects.size()))
                    break;
            }
        }
        e.rects.resize(n0);
        radius /= 2;
    }

    // 清 r2 内「非洞」的状态字节（不影响图像，但原版有这一步）
    for (int y = e.r2.y0; y <= e.r2.y1; ++y)
        for (int x = e.r2.x0; x <= e.r2.x1; ++x)
            if ((sampleSt(e, x, y) & 0xC0) == 0)
                sampleSset(e, x, y, 0);
}

void fillSample(QImage &img, const std::vector<quint8> &bits, int w, int h)
{
    if (w <= 0 || h <= 0 || bits.size() < size_t(w) * size_t(h))
        return;

    SampleEng e;
    e.w = w;
    e.h = h;
    // 图像缓冲带四周留白（kSamplePad）—— 见 samplePx 的说明，这是「掩码贴边就崩」的修复点。
    e.imgStride = (w + 2 * kSamplePad) * 4;
    e.img.assign(size_t(e.imgStride) * size_t(h + 2 * kSamplePad), 0);
    for (int y = 0; y < h; ++y)
        std::memcpy(e.img.data() + size_t(y + kSamplePad) * e.imgStride
                        + size_t(kSamplePad) * 4,
                    img.constScanLine(y), size_t(w) * 4);

    constexpr int kStPad = 20;
    e.stStride = w + 2;
    e.stOff = kStPad * e.stStride;
    e.st.assign(size_t(e.stStride) * size_t(h + 2 * kStPad), 0);
    for (int y = 0; y < h; ++y) {
        quint8 *row = e.st.data() + size_t(e.stOff + y * e.stStride);
        const quint8 *b = bits.data() + size_t(y) * w;
        for (int x = 0; x < w; ++x)
            row[x] = b[x] ? 0x40 : 0x00;
    }

    // ⚠️ job 必须是全图（r2 = v84[0] = job 决定 safe1）；换成洞 bbox 会让搜索窗口全错。
    std::vector<SampleJob> jobs;
    jobs.push_back(SampleJob { 0, SampleBox { 0, 0, w - 1, h - 1 } });

    if (samplePrep(e, jobs) == 0)
        return;
    sampleFlood(e);
    for (const SamplePt &s : e.seeds)
        sampleD90(e, s.x, s.y);
    sampleSynth(e);

    for (int y = 0; y < h; ++y)
        std::memcpy(img.scanLine(y),
                    e.img.data() + size_t(y + kSamplePad) * e.imgStride
                        + size_t(kSamplePad) * 4,
                    size_t(w) * 4);
}

} // namespace detail
} // namespace algo
