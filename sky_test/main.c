/*
 * =====================================================================
 *  Локализация звёзд на изображении звёздного неба (звёздный датчик)
 * =====================================================================
 *
 *  Назначение программы
 *  --------------------
 *  Прочитать 24-битный BMP-файл размером 512x512 (изображение участка
 *  ночного неба), найти на нём отдельные звёзды и для каждой определить:
 *    - набор пикселей, из которых она состоит (координаты + яркость);
 *    - суммарную яркость;
 *    - субпиксельный центр масс (фотоцентр) — взвешенное по яркости
 *      среднее координат, дающее точность лучше одного пикселя.
 *
 *  Вход : BMP, 24 бита на пиксель, без сжатия (BI_RGB).
 *  Выход: вывод в консоль + файл "stars.txt" со списком звёзд.
 *
 *  Алгоритм по шагам
 *  -----------------
 *   1) Загружаем BMP и переводим его в полутоновое (gray) изображение:
 *      gray = (R + G + B) / 3. На сером небе цветовая информация не
 *      нужна — важна только яркость.
 *   2) Оцениваем фон (среднее mean и СКО std по всему кадру) и считаем
 *      порог бинаризации:  threshold = mean + K * std.
 *      Пиксели ярче порога считаем «звёздными», остальные — фоном.
 *      Такой адаптивный порог устойчив к разному уровню засветки.
 *   3) Алгоритмом BFS (поиск в ширину) находим связные области из
 *      «звёздных» пикселей с 8-связностью (учитываем диагональных
 *      соседей — иначе одна звезда может «развалиться» на несколько).
 *   4) Для каждой найденной области считаем фотоцентр:
 *           Xc = Σ(x_i * I_i) / Σ(I_i)
 *           Yc = Σ(y_i * I_i) / Σ(I_i)
 *      Использование яркости как веса даёт субпиксельную точность —
 *      именно это и нужно звёздному датчику для астроориентации.
 *   5) Слишком маленькие пятна (< MIN_PIXELS) считаем шумом и
 *      отбрасываем.
 *   6) Печатаем результат и пишем его в stars.txt.
 *
 *  Запуск:
 *      ./sky_test                 # возьмёт ../task1.bmp по умолчанию
 *      ./sky_test path/to.bmp     # явный путь
 * =====================================================================
 */

#include <stdio.h>      /* fopen/fread/printf/fprintf                   */
#include <stdlib.h>     /* malloc/calloc/realloc/free                   */
#include <stdint.h>     /* фиксированные целые типы uint8_t/uint16_t…   */
#include <string.h>     /* memset                                       */
#include <math.h>       /* sqrt                                         */

/*
 * Заголовки BMP описаны в Windows как структуры с выравниванием 1 байт
 * (упакованные, без паддингов). Чтобы fread корректно считал их прямо
 * из файла, временно отключаем выравнивание компилятора через
 * #pragma pack(push,1) … #pragma pack(pop).
 */
#pragma pack(push, 1)

/* BITMAPFILEHEADER — первые 14 байт BMP-файла. */
typedef struct {
    uint16_t bfType;        /* сигнатура 'BM' (0x4D42)                  */
    uint32_t bfSize;        /* полный размер файла в байтах             */
    uint16_t bfReserved1;   /* зарезервировано, должно быть 0           */
    uint16_t bfReserved2;   /* зарезервировано, должно быть 0           */
    uint32_t bfOffBits;     /* смещение от начала файла до пиксельных данных */
} BMPFileHeader;

/* BITMAPINFOHEADER — следующие 40 байт, описывают сам растр. */
typedef struct {
    uint32_t biSize;            /* размер этой структуры (40)           */
    int32_t  biWidth;           /* ширина в пикселях                    */
    int32_t  biHeight;          /* высота; >0 — строки снизу вверх,
                                   <0 — сверху вниз                     */
    uint16_t biPlanes;          /* всегда 1                             */
    uint16_t biBitCount;        /* бит на пиксель (нам нужно 24)        */
    uint32_t biCompression;     /* 0 = BI_RGB (без сжатия)              */
    uint32_t biSizeImage;       /* размер пиксельных данных в байтах    */
    int32_t  biXPelsPerMeter;   /* разрешение по X (не используем)      */
    int32_t  biYPelsPerMeter;   /* разрешение по Y (не используем)      */
    uint32_t biClrUsed;         /* размер палитры (для 24-bit = 0)      */
    uint32_t biClrImportant;    /* «важных» цветов (не используем)      */
} BMPInfoHeader;
#pragma pack(pop)

/*
 * Описание одного «звёздного» пикселя: координаты и яркость.
 * Поле I хранит интенсивность серого (0..255).
 */
typedef struct { int x; int y; int I; } StarPixel;

/*
 * Описание одной найденной звезды (связной области).
 *   pixels/capacity/n_pixels — динамический массив пикселей, растёт
 *       удвоением, чтобы амортизированная стоимость добавления была O(1).
 *   xc, yc                   — субпиксельный центр масс (фотоцентр).
 *   total_intensity          — суммарная яркость всех пикселей звезды.
 */
typedef struct {
    int id;                 /* порядковый номер (1..N)                  */
    StarPixel *pixels;      /* массив принадлежащих звезде пикселей     */
    int n_pixels;           /* сколько пикселей уже записано            */
    int capacity;           /* выделенная вместимость массива pixels    */
    double xc;              /* X-координата центра масс (субпиксельная) */
    double yc;              /* Y-координата центра масс (субпиксельная) */
    long total_intensity;   /* Σ I_i                                    */
} Star;

/*
 * Параметры алгоритма.
 *  MIN_PIXELS  — минимальное число пикселей в кластере, чтобы считать
 *                его звездой (защита от одиночных «горячих» пикселей).
 *  THRESHOLD_K — коэффициент при std при расчёте порога:
 *                threshold = mean + K*std. K=5 даёт очень малую
 *                вероятность ложного срабатывания на гауссовом шуме.
 */
#define MIN_PIXELS   3
#define THRESHOLD_K  5.0

/* ------------------------------------------------------------------ */
/*  Загрузка BMP и преобразование в полутоновое изображение.          */
/*  Возвращает буфер размера w*h (по байту на пиксель) или NULL при   */
/*  ошибке. Размеры пишутся в *out_w, *out_h.                          */
/* ------------------------------------------------------------------ */
static uint8_t *load_bmp_gray(const char *path, int *out_w, int *out_h) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror("fopen"); return NULL; }   /* нет файла / прав    */

    BMPFileHeader fh;
    BMPInfoHeader ih;
    /* Считываем оба заголовка как сырые блоки байт. */
    if (fread(&fh, sizeof(fh), 1, f) != 1) { fclose(f); return NULL; }
    if (fread(&ih, sizeof(ih), 1, f) != 1) { fclose(f); return NULL; }

    /* Сигнатура 'BM' — 0x42 0x4D, в little-endian читается как 0x4D42. */
    if (fh.bfType != 0x4D42) {
        fprintf(stderr, "Не BMP файл\n"); fclose(f); return NULL;
    }
    /* Поддерживаем только простейший формат: 24-bit RGB без сжатия.   */
    if (ih.biBitCount != 24 || ih.biCompression != 0) {
        fprintf(stderr, "Поддерживается только 24-bit несжатый BMP\n");
        fclose(f); return NULL;
    }

    int w = ih.biWidth;
    int h = ih.biHeight;
    /*
     * В BMP высота может быть отрицательной — тогда строки идут сверху
     * вниз. При положительной высоте строки в файле лежат снизу вверх,
     * и при заполнении буфера их нужно «перевернуть» — заводим флаг.
     */
    int flipped = (h > 0);
    if (h < 0) h = -h;

    /*
     * Каждая строка пикселей в BMP выровнена на 4 байта.
     * row_size = ((bits_per_pixel * width + 31) / 32) * 4.
     * Для 24-bit это число байт на строку с учётом возможного паддинга.
     */
    int row_size = ((24 * w + 31) / 32) * 4;
    uint8_t *row  = (uint8_t *)malloc(row_size);          /* буфер одной строки */
    uint8_t *gray = (uint8_t *)malloc((size_t)w * h);     /* итоговая картинка   */
    if (!row || !gray) { free(row); free(gray); fclose(f); return NULL; }

    /* Прыгаем к началу пиксельных данных — оно указано в bfOffBits.   */
    fseek(f, fh.bfOffBits, SEEK_SET);
    for (int i = 0; i < h; ++i) {
        /* Читаем целиком строку (с паддингом) — так проще. */
        if (fread(row, 1, row_size, f) != (size_t)row_size) {
            free(row); free(gray); fclose(f); return NULL;
        }
        /* Если строки идут снизу вверх — кладём i-ю прочитанную строку
           в позицию (h-1-i) итогового буфера, чтобы y=0 был сверху. */
        int y = flipped ? (h - 1 - i) : i;
        for (int x = 0; x < w; ++x) {
            /* Порядок байт в 24-bit BMP — BGR, а не RGB. */
            uint8_t b = row[3 * x + 0];
            uint8_t g = row[3 * x + 1];
            uint8_t r = row[3 * x + 2];
            /* Простейшее усреднение каналов: для серых снимков неба
               точная формула яркости (0.299R+0.587G+0.114B) не нужна. */
            gray[(size_t)y * w + x] = (uint8_t)((r + g + b) / 3);
        }
    }
    free(row);
    fclose(f);

    *out_w = w; *out_h = h;
    return gray;
}

/* ------------------------------------------------------------------ */
/*  Расчёт порога бинаризации по всему изображению.                    */
/*  Считаем среднее и дисперсию «в один проход» через суммы Σx и Σx²: */
/*      Var(X) = E[X²] − (E[X])²                                       */
/*  Затем порог: threshold = mean + K * std.                           */
/* ------------------------------------------------------------------ */
static int compute_threshold(const uint8_t *img, int w, int h) {
    double sum = 0.0, sum2 = 0.0;
    size_t n = (size_t)w * h;
    for (size_t i = 0; i < n; ++i) {
        sum  += img[i];
        sum2 += (double)img[i] * img[i];
    }
    double mean = sum / n;
    double var  = sum2 / n - mean * mean;
    /* Из-за погрешностей округления var может оказаться чуть < 0. */
    double sd   = var > 0 ? sqrt(var) : 0.0;
    double t    = mean + THRESHOLD_K * sd;
    /* Защита от «вырожденных» порогов: ниже 1 — поймаем шум, выше 254
       — не поймаем вообще ничего. */
    if (t < 1)   t = 1;
    if (t > 254) t = 254;
    printf("Фон: mean=%.2f, std=%.2f, threshold=%.2f\n", mean, sd, t);
    return (int)t;
}

/* ------------------------------------------------------------------ */
/*  Добавление пикселя в звезду с удвоением вместимости массива.       */
/*  Стратегия «удваиваем при заполнении» даёт амортизированную         */
/*  сложность O(1) на одну вставку.                                    */
/* ------------------------------------------------------------------ */
static void star_add_pixel(Star *s, int x, int y, int I) {
    if (s->n_pixels == s->capacity) {
        s->capacity = s->capacity ? s->capacity * 2 : 16;
        s->pixels   = (StarPixel *)realloc(s->pixels,
                                           s->capacity * sizeof(StarPixel));
    }
    s->pixels[s->n_pixels].x = x;
    s->pixels[s->n_pixels].y = y;
    s->pixels[s->n_pixels].I = I;
    s->n_pixels++;
}

/* =================================================================== */
/*                              main                                   */
/* =================================================================== */
int main(int argc, char **argv) {
    /*
     * Путь к BMP. По умолчанию используем "../task1.bmp" — это удобно
     * при запуске из каталога сборки cmake-build-debug/, где лежит
     * исполняемый файл, а сам BMP — в корне проекта.
     */
    const char *path = (argc > 1) ? argv[1] : "../task1.bmp";

    int w, h;
    uint8_t *img = load_bmp_gray(path, &w, &h);
    if (!img) return 1;
    printf("Загружено: %s (%dx%d)\n", path, w, h);

    /* Шаг 2: глобальный порог mean + K*std. */
    int threshold = compute_threshold(img, w, h);

    /*
     * labels[i] — номер звезды, к которой принадлежит i-й пиксель,
     *             либо 0, если пиксель ещё не обработан/относится к фону.
     * queue     — массив индексов для BFS. Размер w*h гарантирует,
     *             что мы никогда не выйдем за его границы (в худшем
     *             случае в очередь попадёт каждый пиксель ровно один раз).
     * calloc обнуляет labels — это важно (0 = «не размечен»).
     */
    int *labels = (int *)calloc((size_t)w * h, sizeof(int));
    int *queue  = (int *)malloc((size_t)w * h * sizeof(int));
    if (!labels || !queue) { free(img); free(labels); free(queue); return 1; }

    Star *stars = NULL;             /* динамический массив звёзд        */
    int   n_stars = 0, cap_stars = 0;

    /*
     * 8-связность: смещения к 8 соседям (включая диагональные).
     * Без диагоналей одна звезда легко распадается на несколько
     * фрагментов, потому что её форма на матрице обычно «крестовая».
     */
    const int dx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    const int dy[8] = {-1,-1,-1,  0, 0,  1, 1, 1};

    /* Шаг 3: проходим по всем пикселям и от каждого «яркого+неразмеченного»
       запускаем BFS, помечая все связанные с ним яркие соседи. */
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t idx = (size_t)y * w + x;
            if (labels[idx] != 0)        continue; /* уже в какой-то звезде */
            if (img[idx]    < threshold) continue; /* фон                   */

            int new_label = n_stars + 1;  /* нумеруем звёзды с 1            */
            labels[idx] = new_label;

            /* Локальная очередь для BFS внутри одной компоненты. */
            int qhead = 0, qtail = 0;
            queue[qtail++] = (int)idx;

            Star s;
            memset(&s, 0, sizeof(s));     /* все поля = 0/NULL              */

            /* ------------------ BFS ------------------ */
            while (qhead < qtail) {
                int cur = queue[qhead++];
                int cx  = cur % w;        /* обратное преобразование индекса */
                int cy  = cur / w;
                int I   = img[cur];
                star_add_pixel(&s, cx, cy, I);

                /* Просматриваем 8 соседей. */
                for (int k = 0; k < 8; ++k) {
                    int nx = cx + dx[k];
                    int ny = cy + dy[k];
                    /* Отсечь выход за границы изображения. */
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    size_t nidx = (size_t)ny * w + nx;
                    if (labels[nidx] != 0)        continue; /* уже размечен */
                    if (img[nidx]    < threshold) continue; /* фон          */
                    /* Помечаем СРАЗУ при постановке в очередь — иначе
                       один и тот же пиксель попадёт в очередь несколько
                       раз через разных соседей. */
                    labels[nidx] = new_label;
                    queue[qtail++] = (int)nidx;
                }
            }
            /* ----------------- /BFS ------------------ */

            /* Шаг 5: фильтр шума — слишком маленькие кластеры выкидываем. */
            if (s.n_pixels < MIN_PIXELS) { free(s.pixels); continue; }

            /*
             * Шаг 4: фотоцентр (взвешенный центр масс).
             * Веса = яркости пикселей: яркое ядро звезды «тянет» центр
             * к себе сильнее, чем тусклые края. Это даёт точность лучше
             * одного пикселя — то, ради чего вся затея.
             */
            double sx = 0, sy = 0;
            long   sumI = 0;
            for (int i = 0; i < s.n_pixels; ++i) {
                sx   += (double)s.pixels[i].x * s.pixels[i].I;
                sy   += (double)s.pixels[i].y * s.pixels[i].I;
                sumI += s.pixels[i].I;
            }
            s.total_intensity = sumI;
            /* На всякий случай защита от деления на 0 (sumI=0 — теоретически
               невозможно, т.к. все I >= threshold >= 1, но пусть будет). */
            s.xc = sumI > 0 ? sx / sumI : 0.0;
            s.yc = sumI > 0 ? sy / sumI : 0.0;

            /* Кладём готовую звезду в общий список (тот же приём с
               удвоением вместимости). */
            if (n_stars == cap_stars) {
                cap_stars = cap_stars ? cap_stars * 2 : 16;
                stars = (Star *)realloc(stars, cap_stars * sizeof(Star));
            }
            s.id = n_stars + 1;
            stars[n_stars++] = s;
        }
    }

    printf("\nНайдено звёзд: %d\n", n_stars);

    /*
     * Шаг 6: выводим результаты:
     *   - в stdout — компактно (по 10 пикселей на звезду, чтобы
     *     не засорять консоль);
     *   - в stars.txt — полностью, все пиксели каждой звезды.
     */
    FILE *out = fopen("stars.txt", "w");
    if (out) {
        fprintf(out, "# stars detected: %d\n", n_stars);
        fprintf(out, "# format: star id  npix  sumI  Xc  Yc  then per-pixel (x,y,I)\n");
    }

    for (int i = 0; i < n_stars; ++i) {
        Star *s = &stars[i];
        printf("\nЗвезда #%d: пикселей=%d, sumI=%ld, центр масс=(%.3f, %.3f)\n",
               s->id, s->n_pixels, s->total_intensity, s->xc, s->yc);
        if (out) {
            fprintf(out, "\nstar %d  npix=%d  sumI=%ld  Xc=%.4f  Yc=%.4f\n",
                    s->id, s->n_pixels, s->total_intensity, s->xc, s->yc);
        }
        /* В консоль печатаем максимум 10 пикселей — для контроля. */
        int show = s->n_pixels < 10 ? s->n_pixels : 10;
        for (int k = 0; k < show; ++k) {
            printf("   (x=%d, y=%d, I=%d)\n",
                   s->pixels[k].x, s->pixels[k].y, s->pixels[k].I);
        }
        if (s->n_pixels > show) printf("   ... (+%d пикс.)\n", s->n_pixels - show);
        /* В файл — все пиксели звезды, без ограничений. */
        if (out) {
            for (int k = 0; k < s->n_pixels; ++k) {
                fprintf(out, "  x=%d y=%d I=%d\n",
                        s->pixels[k].x, s->pixels[k].y, s->pixels[k].I);
            }
        }
        /* Освобождаем массив пикселей именно этой звезды сразу, как
           только он больше не нужен — экономим память на крупных
           изображениях. */
        free(s->pixels);
    }
    if (out) fclose(out);

    /* Финальная зачистка всех глобальных буферов. */
    free(stars);
    free(labels);
    free(queue);
    free(img);
    return 0;
}
