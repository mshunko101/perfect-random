/*--------------------------------------------------------------
 *  freq_hist.c — Частотная диаграмма выпадения случайных чисел
 *  Чистый WinAPI + GDI, один файл, без внешних зависимостей.
 *
 *  Сборка:
 *    MinGW :  gcc freq_hist.c -o freq_hist.exe -lgdi32 -luser32 -mwindows
 *    MSVC  :  cl /utf-8 freq_hist.c user32.lib gdi32.lib /link /SUBSYSTEM:WINDOWS
 *
 *  ГОРЯЧИЕ КЛАВИШИ: Space — пауза/пуск, R — сброс, +/- — скорость
 *
 *  КАК РАСШИРЯТЬ (всё в конце файла, раздел «ТОЧКИ РАСШИРЕНИЯ»):
 *    1. Новый ГПСЧ          -> две функции + строка в g_rngs
 *    2. Новая характеристика -> функция fmt + строка в g_features
 *    3. Новая панель/график  -> функция draw_* + вызов в paint()
 *--------------------------------------------------------------*/
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "Resource.h"
#include "../../versions/crypto-non-crypto/perfect_random.hpp"

#define ID_VIEW_HIST   400
#define ID_VIEW_NOISE  401
#define ID_NOISE_FIRST 410                 /* +0..2 : 256, 512, 1024 */
static const int g_noiseSizes[] = { 256, 512, 1024 };
static HMENU g_menuView;
static HWND   g_hwnd;
static HFONT  g_font, g_fontB, g_fontS, g_fontLbl;
static HMENU  g_menuGen, g_menuBin;
static HINSTANCE g_hInst;
static void text_xy(HDC hdc, int x, int y, const wchar_t* s);
static INT_PTR CALLBACK AboutDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM);

 /* ================= 1. ГЕНЕРАТОРЫ (плагины) ================= */

typedef struct Rng {
    const wchar_t* name;
    void     (*init)      (void* st, unsigned seed);
    double   (*next01)    (void* st);          /* число в [0,1)            */
    unsigned (*nextRaw)   (void* st);          /* сырые биты; NULL →        */
    /* байт = next01 * 256       */
    void     (*stateLine) (int line, wchar_t* buf, size_t n);
} Rng;

/* --- LCG: «как классический rand()», слабый — для наглядного сравнения --- */
typedef struct { uint64_t s; } LcgState;
static void lcg_init(void* st, unsigned seed) {
    ((LcgState*)st)->s = seed * 6364136223846793005ULL + 1442695040888963407ULL;
}
static uint64_t lcg_step(LcgState* s) {
    return s->s = s->s * 6364136223846793005ULL + 1442695040888963407ULL;
}
static double lcg_next01(void* p) {
    return (double)(lcg_step((LcgState*)p) >> 11) * (1.0 / 9007199254740992.0);
}
static unsigned lcg_raw(void* p) {
    return (unsigned)(lcg_step((LcgState*)p) >> 32);
}

/* --- xorshift64* --- */
typedef struct { uint64_t s; } XsState;
static void xs_init(void* st, unsigned seed) {
    ((XsState*)st)->s = seed ? (((uint64_t)seed << 32) | seed) : 88172645ULL;
}
static uint64_t xs_step(XsState* s) {
    uint64_t x = s->s;
    x ^= x >> 12;  x ^= x << 25;  x ^= x >> 27;
    return s->s = x;
}
static double xs_next01(void* p) {
    return (double)(xs_step((XsState*)p) * 2685821657736338717ULL)
        * (1.0 / 18446744073709551616.0);
}
static unsigned xs_raw(void* p) {
    return (unsigned)((xs_step((XsState*)p) * 2685821657736338717ULL) >> 32);
}

/* --- PCG32 --- */
typedef struct { uint64_t state, inc; } PcgState;
static void pcg_init(void* st, unsigned seed) {
    PcgState* s = (PcgState*)st;
    s->state = seed;  s->inc = 1442695040888963407ULL | 1;
    for (int i = 0; i < 3; i++)
        s->state = s->state * 6364136223846793005ULL + s->inc;
}
static uint32_t pcg_out(PcgState* s) {
    uint64_t old = s->state;
    s->state = old * 6364136223846793005ULL + s->inc;
    uint32_t x = (uint32_t)(((old >> 18) ^ old) >> 27);
    uint32_t r = (uint32_t)(old >> 59);
    return (x >> r) | (x << ((32 - r) & 31));
}
static double pcg_next01(void* p) {
    return (double)pcg_out((PcgState*)p) * (1.0 / 4294967296.0);
}
static unsigned pcg_raw(void* p) {
    return (unsigned)pcg_out((PcgState*)p);
}

/* --- cascade_prng / cascade_prng64 ------------------------------ */
/*  Состояние каскада живёт в статике: seed/сброс выполняет seed().  */
static perfect_random::cascade_prng   g_c31(40);
static perfect_random::cascade_prng64 g_c61(40);

static void c31_init(void*, unsigned s) { g_c31.seed((std::uint64_t)s); }
static double c31_next01(void*) {
    return (double)g_c31.generate_raw() /
        (double)perfect_random::cascade_prng::M;
}
static unsigned c31_raw(void*) { return (unsigned)g_c31.generate_raw(); }
static void c31_state(int ln, wchar_t* b, size_t n) {
    switch (ln) {
    case 0: swprintf(b, n, L"a=%llu  b=%llu",
        (unsigned long long)g_c31.get_a(),
        (unsigned long long)g_c31.get_b()); break;
    case 1: swprintf(b, n, L"c=%llu  счётчик=%d  фаза=%d",
        (unsigned long long)g_c31.get_c(),
        g_c31.get_counter(), g_c31.get_out_idx()); break;
    default: b[0] = 0;
    }
}

static void c61_init(void*, unsigned s) { g_c61.seed((std::uint64_t)s); }
static double c61_next01(void*) {
    return (double)g_c61.generate_raw() /
        (double)perfect_random::cascade_prng64::M;
}
static unsigned c61_raw(void*) { return (unsigned)g_c61.generate_raw(); }
static void c61_state(int ln, wchar_t* b, size_t n) {
    switch (ln) {
    case 0: swprintf(b, n, L"a=%llu", (unsigned long long)g_c61.get_a()); break;
    case 1: swprintf(b, n, L"b=%llu", (unsigned long long)g_c61.get_b()); break;
    case 2: swprintf(b, n, L"c=%llu", (unsigned long long)g_c61.get_c()); break;
    case 3: swprintf(b, n, L"счётчик=%d  фаза=%d  N=%u",
        g_c61.get_counter(), g_c61.get_out_idx(),
        (unsigned)g_c61.get_N()); break;
    default: b[0] = 0;
    }
}

/* РЕЕСТР ГЕНЕРАТОРОВ — добавить свой = дописать строку */
static Rng g_rngs[] = {
  { L"LCG (аналог rand())",    lcg_init, lcg_next01, lcg_raw, NULL      },
  { L"xorshift64*",            xs_init,  xs_next01,  xs_raw,  NULL      },
  { L"PCG32",                  pcg_init, pcg_next01, pcg_raw, NULL      },
  { L"perfect_random (M31)",     c31_init, c31_next01, c31_raw, c31_state },
  { L"perfect_random (M61)",   c61_init, c61_next01, c61_raw, c61_state },
};
#define RNG_COUNT (sizeof(g_rngs)/sizeof(g_rngs[0]))


/* ================= 2. МОДЕЛЬ ДАННЫХ И СТАТИСТИКА ================= */

#define MAX_BINS 128

typedef struct {
    int  bins;                              /* число интервалов на [0,1) */
    unsigned long long counts[MAX_BINS];    /* попадания в интервалы     */
    unsigned long long total;               /* всего чисел               */
    double sum, sum2, mn, mx;               /* для среднего/дисперсии    */
    int  rngIdx;                            /* активный генератор        */
    unsigned char rngState[64];             /* состояние генератора      */
    int  running;                           /* идёт генерация?           */
    unsigned batch;                         /* чисел за один тик таймера */
} Model;

typedef struct {                            /* вычисляемые характеристики */
    double mean, var, sigma;
    double chi2, df;                        /* хи-квадрат и число степеней */
    double maxDev;                          /* макс. отклонение частоты    */
    double entropy;                         /* нормированная энтропия      */
} Stats;

static void model_init(Model* m, int rngIdx, int bins) {
    memset(m, 0, sizeof(*m));
    m->bins = bins;  m->rngIdx = rngIdx;
    m->mn = 1.0;  m->mx = 0.0;
    m->batch = 20000;
    g_rngs[rngIdx].init(m->rngState, (unsigned)GetTickCount());
}

static void model_add(Model* m, double x) {
    int i = (int)(x * m->bins);
    if (i < 0) i = 0;
    if (i >= m->bins) i = m->bins - 1;
    m->counts[i]++;  m->total++;
    m->sum += x;  m->sum2 += x * x;
    if (x < m->mn) m->mn = x;
    if (x > m->mx) m->mx = x;
}

static void model_stats(const Model* m, Stats* st) {
    double N = (double)m->total;
    st->mean = N > 0 ? m->sum / N : 0.0;
    st->var = N > 1 ? (m->sum2 - N * st->mean * st->mean) / (N - 1) : 0.0;
    if (st->var < 0) st->var = 0;
    st->sigma = sqrt(st->var);
    st->chi2 = 0;  st->df = m->bins - 1;
    st->maxDev = 0;  st->entropy = 0;
    if (m->total > 0) {
        double exp = (double)m->total / m->bins;
        for (int i = 0; i < m->bins; i++) {
            double d = (double)m->counts[i] - exp;
            st->chi2 += d * d / exp;
            double p = (double)m->counts[i] / N;
            if (p > 0) st->entropy -= p * log(p) / log((double)m->bins);
            double dev = fabs(p - 1.0 / m->bins);
            if (dev > st->maxDev) st->maxDev = dev;
        }
    }
}




/* ============ 2.5 ШУМОВАЯ КАРТА (битовый тест «на глаз») ============ */
/*  Каждый байт выдачи генератора → яркость одного пикселя.            */

static BYTE* g_noiseBits = NULL;
static HBITMAP           g_noiseBmp = NULL;
static HDC               g_noiseDC = NULL;
static int               g_noiseSize = 512;
static unsigned long long g_noisePos = 0;   /* всего записано байт   */
static int               g_view = 0;   /* 0 — диаграмма, 1 — шум */

static void noise_free(void) {
    if (g_noiseDC)  DeleteDC(g_noiseDC);
    if (g_noiseBmp) DeleteObject(g_noiseBmp);
    g_noiseDC = NULL;  g_noiseBmp = NULL;  g_noiseBits = NULL;
}

static void noise_reset(void) {
    if (!g_noiseBits) return;
    for (int i = 0; i < g_noiseSize * g_noiseSize; i++)
        ((DWORD*)g_noiseBits)[i] = 0;               /* чёрный фон */
    g_noisePos = 0;
}

static void noise_alloc(int size) {
    noise_free();
    g_noiseSize = size;
    BITMAPINFO bi = { 0 };
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;                /* top-down  */
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = NULL;
    g_noiseBmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    g_noiseBits = (BYTE*)bits;
    g_noiseDC = CreateCompatibleDC(NULL);
    SelectObject(g_noiseDC, g_noiseBmp);
    noise_reset();
}

static BYTE rng_byte(const Model* m) {
    const Rng* r = &g_rngs[m->rngIdx];
    if (r->nextRaw) return (BYTE)(r->nextRaw((void*)m->rngState) & 0xFF);
    return (BYTE)(r->next01((void*)m->rngState) * 256.0);
}

static void noise_fill(const Model* m, unsigned n) {
    if (!g_noiseBits) return;
    unsigned long long total = (unsigned long long)g_noiseSize * g_noiseSize;
    DWORD* px = (DWORD*)g_noiseBits;
    for (unsigned i = 0; i < n; i++) {
        BYTE b = rng_byte(m);
        px[g_noisePos % total] = RGB(b, b, b);
        g_noisePos++;
    }
}

/* --- отрисовка карты в области графика --- */
static void draw_noise(HDC mem, const RECT* plot, const Model* m) {
    (void)m;
    int W = plot->right - plot->left, H = plot->bottom - plot->top;
    int S = (W < H ? W : H) - 24;
    if (S < 64) S = 64;
    int x0 = plot->left + (W - S) / 2;
    int y0 = plot->top + (H - S) / 2;

    SetStretchBltMode(mem, COLORONCOLOR);
    StretchBlt(mem, x0, y0, S, S, g_noiseDC, 0, 0, g_noiseSize, g_noiseSize, SRCCOPY);

    HBRUSH ed = CreateSolidBrush(RGB(190, 195, 205));
    RECT fr = { x0 - 1, y0 - 1, x0 + S + 1, y0 + S + 1 };
    FrameRect(mem, &fr, ed);
    DeleteObject(ed);

    unsigned long long total = (unsigned long long)g_noiseSize * g_noiseSize;
    unsigned passes = (unsigned)(g_noisePos / total);
    wchar_t buf[128];
    SelectObject(mem, g_fontS);
    SetTextColor(mem, RGB(90, 95, 105));
    swprintf(buf, 128, L"карта %d×%d · записано %llu байт · проходов: %u%s",
        g_noiseSize, g_noiseSize, g_noisePos, passes,
        passes == 0 ? L" (заполняется…)" : L"");
    text_xy(mem, x0, y0 + S + 8, buf);
}


/* ================= 3. ХАРАКТЕРИСТИКИ (плагины-фичи) ================= */
/*  Новая фича = функция fmt + строка в таблице g_features. Больше ничего. */

typedef struct {
    const wchar_t* name;
    void (*fmt)(const Model*, const Stats*, wchar_t* buf, size_t n);
} Feature;

static void f_n(const Model* m, const Stats*, wchar_t* b, size_t n) { swprintf(b, n, L"%llu", m->total); }
static void f_mean(const Model*, const Stats* s, wchar_t* b, size_t n) { swprintf(b, n, L"%.6f  (теор. 0.5)", s->mean); }
static void f_var(const Model*, const Stats* s, wchar_t* b, size_t n) { swprintf(b, n, L"%.6f  (теор. 0.0833)", s->var); }
static void f_sig(const Model*, const Stats* s, wchar_t* b, size_t n) { swprintf(b, n, L"%.6f", s->sigma); }
static void f_chi2(const Model*, const Stats* s, wchar_t* b, size_t n) { swprintf(b, n, L"%.1f   (df=%.0f, норма ~%.0f)", s->chi2, s->df, s->df); }
static void f_dev(const Model*, const Stats* s, wchar_t* b, size_t n) { swprintf(b, n, L"%.4f %%", s->maxDev * 100); }
static void f_ent(const Model*, const Stats* s, wchar_t* b, size_t n) { swprintf(b, n, L"%.6f  (макс. 1.0)", s->entropy); }

/* РЕЕСТР ХАРАКТЕРИСТИК — добавить свою = дописать строку */
static Feature g_features[] = {
  { L"Объём выборки N",            f_n   },
  { L"Среднее  M[X]",              f_mean},
  { L"Дисперсия D[X]",             f_var },
  { L"СКО",                        f_sig },
  { L"χ² (равномерность)",         f_chi2},
  { L"Макс. отклонение частоты",   f_dev },
  { L"Энтропия распределения",     f_ent },
};
#define FEAT_COUNT (sizeof(g_features)/sizeof(g_features[0]))

/* ================= 4. ПРИЛОЖЕНИЕ ================= */

#define ID_GEN_FIRST 100
#define ID_BIN_FIRST 200          /* +0..4 : 5,10,20,50,100 */
#define ID_RUN       300
#define ID_RESET     301
#define ID_FASTER    302
#define ID_SLOWER    303
#define ID_ABOUT     304

static const int    g_binsOpts[] = { 5, 10, 20, 50, 100 };
static const unsigned g_speeds[] = { 2000, 20000, 200000 };
static int g_speedIdx = 1;

static Model  g_model;
static double g_rate = 0.0;               /* чисел в секунду */

/* --- построение меню --- */
static void build_menu(HWND hwnd) {
    HMENU bar = CreateMenu();
    g_menuGen = CreatePopupMenu();
    for (unsigned i = 0; i < RNG_COUNT; i++)
        AppendMenuW(g_menuGen, MF_STRING | (i == (unsigned)g_model.rngIdx ? MF_CHECKED : 0),
            ID_GEN_FIRST + i, g_rngs[i].name);
    g_menuBin = CreatePopupMenu();
    wchar_t buf[64];
    for (int i = 0; i < 5; i++) {
        swprintf(buf, 64, L"%d интервалов", g_binsOpts[i]);
        AppendMenuW(g_menuBin, MF_STRING | (g_binsOpts[i] == g_model.bins ? MF_CHECKED : 0),
            ID_BIN_FIRST + i, buf);
    }

    g_menuView = CreatePopupMenu();
    AppendMenuW(g_menuView, MF_STRING | (g_view == 0 ? MF_CHECKED : 0), ID_VIEW_HIST,
        L"Частотная диаграмма\tV");
    AppendMenuW(g_menuView, MF_STRING | (g_view == 1 ? MF_CHECKED : 0), ID_VIEW_NOISE,
        L"Шумовая карта (bitmap)\tV");
    AppendMenuW(g_menuView, MF_SEPARATOR, 0, NULL);
    for (int i = 0; i < 3; i++) {
        swprintf(buf, 64, L"Шум %d × %d", g_noiseSizes[i], g_noiseSizes[i]);
        AppendMenuW(g_menuView, MF_STRING | (g_noiseSize == g_noiseSizes[i] ? MF_CHECKED : 0),
            ID_NOISE_FIRST + i, buf);
    }


    HMENU mRun = CreatePopupMenu();
    AppendMenuW(mRun, MF_STRING, ID_RUN, L"Пауза / пуск\tSpace");
    AppendMenuW(mRun, MF_STRING, ID_RESET, L"Сброс\tR");
    AppendMenuW(mRun, MF_SEPARATOR, 0, NULL);
    AppendMenuW(mRun, MF_STRING, ID_FASTER, L"Быстрее\t+");
    AppendMenuW(mRun, MF_STRING, ID_SLOWER, L"Медленнее\t-");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)g_menuGen, L"Генератор");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)g_menuBin, L"Интервалы");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)mRun, L"Работа");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)g_menuView, L"Вид");
    AppendMenuW(bar, MF_POPUP, ID_ABOUT, L"О программе");
    SetMenu(hwnd, bar);
}

/* --- вспомогательное рисование --- */
static void arrow(HDC hdc, int x1, int y1, int x2, int y2) {
    MoveToEx(hdc, x1, y1, NULL);  LineTo(hdc, x2, y2);
    double dx = (double)x2 - x1, dy = (double)y2 - y1, L = sqrt(dx * dx + dy * dy);
    if (L < 1) return;
    dx /= L; dy /= L;
    POINT tip = { x2, y2 };
    MoveToEx(hdc, tip.x, tip.y, NULL);
    LineTo(hdc, tip.x - (int)(10 * dx - 4 * dy), tip.y - (int)(10 * dy + 4 * dx));
    MoveToEx(hdc, tip.x, tip.y, NULL);
    LineTo(hdc, tip.x - (int)(10 * dx + 4 * dy), tip.y - (int)(10 * dy - 4 * dx));
}

static void text_xy(HDC hdc, int x, int y, const wchar_t* s) {
    TextOutW(hdc, x, y, s, (int)wcslen(s));
}

/* --- сама диаграмма (как на образце) --- */
static void draw_hist(HDC mem, const RECT* plot, const Model* m, const Stats* st) {
    (void)st;
    int W = plot->right - plot->left, H = plot->bottom - plot->top;
    double N = (double)m->total, w = 1.0 / m->bins;

    /* масштаб по Y: не меньше теоретического уровня 1 */
    double maxDens = 1.45;
    for (int i = 0; i < m->bins; i++) {
        double dens = N ? (double)m->counts[i] / (N * w) : 0.0;
        if (dens > maxDens) maxDens = dens * 1.15;
    }
    double ysc = H / maxDens;

    /* столбцы */
    HBRUSH fill = CreateSolidBrush(RGB(255, 253, 214));
    HBRUSH edge = CreateSolidBrush(RGB(21, 96, 189));
    HBRUSH lblbg = CreateSolidBrush(RGB(21, 96, 189));
    int bw = W / m->bins;
    int every = m->bins > 20 ? (m->bins + 19) / 20 : 1;   /* метки не чаще ~20 */

    for (int i = 0; i < m->bins; i++) {
        double dens = N ? (double)m->counts[i] / (N * w) : 0.0;
        int h = (int)(dens * ysc + 0.5);
        RECT br = { plot->left + i * bw + 1, plot->bottom - h,
                    plot->left + (i + 1) * bw - 1, plot->bottom };
        FillRect(mem, &br, fill);
        FrameRect(mem, &br, edge);

        if (i % every == 0 && bw >= 14) {
            wchar_t lbl[16];  swprintf(lbl, 16, L"N%d", i + 1);
            SIZE sz;  GetTextExtentPoint32W(mem, lbl, (int)wcslen(lbl), &sz);
            int bx = br.left + (bw - 2 - sz.cx) / 2;
            int by = br.top - sz.cy - 12;
            if (by < plot->top) by = plot->top;
            RECT lr = { bx - 4, by - 2, bx + sz.cx + 4, by + sz.cy + 2 };
            FillRect(mem, &lr, lblbg);
            SetTextColor(mem, RGB(255, 255, 255));
            text_xy(mem, bx, by, lbl);
            SetTextColor(mem, RGB(0, 0, 0));
        }
    }
    DeleteObject(fill);  DeleteObject(edge);  DeleteObject(lblbg);

    /* теоретический уровень f = 1 */
    HPEN dash = CreatePen(PS_DOT, 1, RGB(120, 120, 120));
    HPEN old = (HPEN)SelectObject(mem, dash);
    int yl = plot->bottom - (int)(1.0 * ysc);
    MoveToEx(mem, plot->left, yl, NULL);  LineTo(mem, plot->right, yl);
    SelectObject(mem, old);  DeleteObject(dash);
    SetTextColor(mem, RGB(90, 90, 90));
    text_xy(mem, plot->right - 130, yl - 16, L"f = 1 (теор.)");
    SetTextColor(mem, RGB(0, 0, 0));

    /* оси со стрелками */
    HPEN ax = CreatePen(PS_SOLID, 1, RGB(0, 0, 0));
    old = (HPEN)SelectObject(mem, ax);
    arrow(mem, plot->left, plot->bottom, plot->left - 4, plot->top - 8);
    arrow(mem, plot->left, plot->bottom, plot->right + 14, plot->bottom);
    SelectObject(mem, old);  DeleteObject(ax);

    /* подписи осей */
    SetTextColor(mem, RGB(0, 0, 0));
    text_xy(mem, plot->left - 34, plot->top - 26, L"f(r)");
    text_xy(mem, plot->right + 16, plot->bottom + 4, L"r");
    wchar_t t[32];
    swprintf(t, 32, L"0");                    text_xy(mem, plot->left - 8, plot->bottom + 6, t);
    swprintf(t, 32, L"1");                    text_xy(mem, plot->right - 4, plot->bottom + 6, t);
    swprintf(t, 32, L"%.2f", maxDens);        text_xy(mem, plot->left - 38, plot->top - 6, t);
    /* границы интервалов — мелкие риски */
    for (int i = 1; i < m->bins; i++) {
        int x = plot->left + i * bw;
        MoveToEx(mem, x, plot->bottom, NULL);  LineTo(mem, x, plot->bottom + 4);
    }
}

/* --- панель характеристик (фичи берутся из g_features) --- */
static void draw_panel(HDC mem, int cw, int ch, const Model* m, const Stats* st) {
    int pw = 300, px = cw - pw;
    RECT pr = { px, 12, cw - 12, ch - 24 };
    HBRUSH bg = CreateSolidBrush(RGB(246, 247, 251));
    HBRUSH ed = CreateSolidBrush(RGB(190, 195, 205));
    FillRect(mem, &pr, bg);  FrameRect(mem, &pr, ed);
    DeleteObject(bg);  DeleteObject(ed);

    int y = pr.top + 12;
    SelectObject(mem, g_fontB);
    SetTextColor(mem, RGB(30, 60, 120));
    text_xy(mem, px + 14, y, L"ХАРАКТЕРИСТИКИ");  y += 26;

    SelectObject(mem, g_fontS);
    SetTextColor(mem, RGB(90, 95, 105));
    text_xy(mem, px + 14, y, L"Генератор:");  y += 18;
    SelectObject(mem, g_font);
    SetTextColor(mem, RGB(0, 0, 0));
    text_xy(mem, px + 14, y, g_rngs[m->rngIdx].name);  y += 24;


    if (g_rngs[m->rngIdx].stateLine) {
        wchar_t sb[160];
        SelectObject(mem, g_fontS);
        SetTextColor(mem, RGB(90, 95, 105));
        text_xy(mem, px + 14, y, L"Состояние (a, b, c):");  y += 17;
        SelectObject(mem, g_fontS);
        SetTextColor(mem, RGB(20, 20, 20));
        for (int ln = 0; ; ++ln) {
            g_rngs[m->rngIdx].stateLine(ln, sb, 160);
            if (!sb[0]) break;
            text_xy(mem, px + 14, y, sb);  y += 17;
        }
        y += 10;
    }


    SelectObject(mem, g_fontS);
    SetTextColor(mem, RGB(90, 95, 105));
    wchar_t buf[160];
    swprintf(buf, 160, L"Скорость: ~%.0f чисел/с", g_rate);
    text_xy(mem, px + 14, y, buf);  y += 18;
    text_xy(mem, px + 14, y, m->running ? L"Статус: идёт генерация" : L"Статус: пауза");
    y += 26;

    HPEN ln = CreatePen(PS_SOLID, 1, RGB(190, 195, 205));
    HPEN old = (HPEN)SelectObject(mem, ln);
    MoveToEx(mem, px + 12, y, NULL);  LineTo(mem, pr.right - 10, y);
    SelectObject(mem, old);  DeleteObject(ln);
    y += 14;

    /* вызов всех подключённых фич — новая появится здесь автоматически */
    for (unsigned f = 0; f < FEAT_COUNT; f++) {
        SelectObject(mem, g_fontS);
        SetTextColor(mem, RGB(90, 95, 105));
        text_xy(mem, px + 14, y, g_features[f].name);
        y += 17;
        SelectObject(mem, g_font);
        SetTextColor(mem, RGB(20, 20, 20));
        g_features[f].fmt(m, st, buf, 160);
        text_xy(mem, px + 14, y, buf);
        y += 32;
    }
}

/* --- отрисовка кадра целиком (двойная буферизация) --- */
static void paint(HDC hdc, int cw, int ch) {
    Stats st;  model_stats(&g_model, &st);

    HDC mem = CreateCompatibleDC(hdc);
    HBITMAP bmp = CreateCompatibleBitmap(hdc, cw, ch);
    HGDIOBJ ob = SelectObject(mem, bmp);

    RECT full = { 0, 0, cw, ch };
    HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(mem, &full, wb);  DeleteObject(wb);

    int panelW = (cw > 720) ? 300 : 0;
    RECT plot = { 60, 48, cw - panelW - 18, ch - 46 };
    if (plot.right - plot.left > 80 && plot.bottom - plot.top > 60) {
        SelectObject(mem, g_font);
        if (plot.right - plot.left > 80 && plot.bottom - plot.top > 60) {
            SelectObject(mem, g_font);
            if (g_view == 1 && g_noiseBits) draw_noise(mem, &plot, &g_model);
            else    draw_hist(mem, &plot, &g_model, &st);
        }

    }
    if (panelW) draw_panel(mem, cw, ch, &g_model, &st);

    BitBlt(hdc, 0, 0, cw, ch, mem, 0, 0, SRCCOPY);
    SelectObject(mem, ob);  DeleteObject(bmp);  DeleteDC(mem);
}

/* --- оконная процедура --- */
static LRESULT CALLBACK wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE:
        g_font = CreateFontW(17, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
            0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontB = CreateFontW(17, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET,
            0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontS = CreateFontW(13, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET,
            0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        g_fontLbl = CreateFontW(13, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET,
            0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        model_init(&g_model, 2, 10);
        build_menu(hwnd);
        SetTimer(hwnd, 1, 30, NULL);
        return 0;

    case WM_TIMER:
        if (g_model.running) {
            static ULONGLONG last = 0;
            ULONGLONG now = GetTickCount64();
            unsigned n = g_model.batch;
            if (g_view == 1)
                noise_fill(&g_model, n);
            else {
                const Rng* r = &g_rngs[g_model.rngIdx];
                for (unsigned i = 0; i < n; i++)
                    model_add(&g_model, r->next01(g_model.rngState));
            }
            if (last) g_rate = n * 1000.0 / (double)(now - last);
            last = now;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        return 0;

    case WM_COMMAND: {
        int id = (int)LOWORD(wp);
        if (id >= ID_GEN_FIRST && id < ID_GEN_FIRST + (int)RNG_COUNT) {
            model_init(&g_model, id - ID_GEN_FIRST, g_model.bins);
            g_rate = 0;
            CheckMenuRadioItem(g_menuGen, ID_GEN_FIRST,
                ID_GEN_FIRST + (int)RNG_COUNT - 1, id, MF_BYCOMMAND);
        }
        else if (id >= ID_BIN_FIRST && id < ID_BIN_FIRST + 5) {
            g_model.bins = g_binsOpts[id - ID_BIN_FIRST];
            model_init(&g_model, g_model.rngIdx, g_model.bins);
            g_rate = 0;
            CheckMenuRadioItem(g_menuBin, ID_BIN_FIRST, ID_BIN_FIRST + 4, id, MF_BYCOMMAND);
        }
        else if (id == ID_RUN)   g_model.running = !g_model.running;
        else if (id == ID_RESET) { model_init(&g_model, g_model.rngIdx, g_model.bins); g_rate = 0; }
        else if (id == ID_FASTER && g_speedIdx < 2) g_model.batch = g_speeds[++g_speedIdx];
        else if (id == ID_SLOWER && g_speedIdx > 0) g_model.batch = g_speeds[--g_speedIdx];
        else if (id == ID_VIEW_HIST || id == ID_VIEW_NOISE) {
            g_view = id - ID_VIEW_HIST;
            CheckMenuRadioItem(g_menuView, ID_VIEW_HIST, ID_VIEW_NOISE, id, MF_BYCOMMAND);
        }
        else if (id >= ID_NOISE_FIRST && id < ID_NOISE_FIRST + 3) {
            noise_alloc(g_noiseSizes[id - ID_NOISE_FIRST]);
            CheckMenuRadioItem(g_menuView, ID_NOISE_FIRST, ID_NOISE_FIRST + 2, id, MF_BYCOMMAND);
        } 
        else if (id == ID_ABOUT)
        {
            DialogBox(g_hInst, MAKEINTRESOURCEW(IDD_ABOUTBOX), hwnd, AboutDlgProc);
            return TRUE;
        }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }

    case WM_KEYDOWN:
        if (wp == VK_SPACE) g_model.running = !g_model.running;
        else if (wp == 'R') { model_init(&g_model, g_model.rngIdx, g_model.bins); g_rate = 0; }
        else if (wp == VK_OEM_PLUS) { if (g_speedIdx < 2) g_model.batch = g_speeds[++g_speedIdx]; }
        else if (wp == VK_OEM_MINUS) { if (g_speedIdx > 0) g_model.batch = g_speeds[--g_speedIdx]; }
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        paint(hdc, ps.rcPaint.right, ps.rcPaint.bottom);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:       InvalidateRect(hwnd, NULL, FALSE); return 0;

    case WM_DESTROY:
        KillTimer(hwnd, 1);
        DeleteObject(g_font); DeleteObject(g_fontB);
        DeleteObject(g_fontS); DeleteObject(g_fontLbl);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmd, int show) {
    (void)hPrev; (void)cmd;
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = wndproc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = L"FreqHistClass";
    RegisterClassW(&wc);
    g_hInst = hInst;
    g_hwnd = CreateWindowExW(0, wc.lpszClassName,
        L"Частотная диаграмма выпадения случайных чисел",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1020, 580,
        NULL, NULL, hInst, NULL);
    ShowWindow(g_hwnd, show);

    MSG m;
    while (GetMessageW(&m, NULL, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    return (int)m.wParam;
}

static INT_PTR CALLBACK AboutDlgProc(HWND hDlg, UINT msg, WPARAM wParam, LPARAM) {
    switch (msg) {
    case WM_INITDIALOG:
        SetDlgItemTextW(hDlg, IDC_ABOUT_TEXT,
            L"Генератор псевдослучайных чисел на основе каскадной модели.\r\n"
            L"Автор: Шунько Михаил Геннадьевич\r\n"
            L"Проект: «Каскадная модель развёртки» (2021–2027)\r\n\r\n"
            L"https://гарчан.бел\r\n");
        return TRUE;
    case WM_COMMAND:
        if (LOWORD(wParam) == IDOK || LOWORD(wParam) == IDCANCEL) {
            EndDialog(hDlg, LOWORD(wParam));
            return TRUE;
        }
        break;
    }
    return FALSE;
}

/* ============================================================
 *  ТОЧКИ РАСШИРЕНИЯ — что менять, чтобы добавить фичу
 *
 *  1) Новый ГПСЧ:
 *     - пара функций *_init / *_next01 по образцу выше;
 *     - строка { L"Имя", my_init, my_next01 } в g_rngs[].
 *     Появится в меню «Генератор» автоматически.
 *
 *  2) Новая характеристика (например, корреляция соседних чисел,
 *     серийный тест, «дыры» в интервалах):
 *     - при желании добавьте поле в Stats и посчитайте в model_stats;
 *     - функция f_myfeature + строка в g_features[].
 *     Появится в правой панели автоматически.
 *
 *  3) Новая панель/график (например, вторая диаграмма, скаттер-плот
 *     пар (r_i, r_i+1), гистограмма запаздываний):
 *     - напишите draw_mypanel(HDC, RECT, ...) по образцу draw_hist;
 *     - вызовите её в paint() после draw_panel.
 *
 *  4) Пакетная обработка: если фиче нужен проход по сырым числам,
 *     заведите кольцевой буфер в Model и копите выборку в model_add —
 *     фича будет читать его из своей fmt-функции.
 * ============================================================ */
