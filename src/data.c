#include "data.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

static int bad_candle(double o, double *h, double *l, double c){
    if(o <= 0 || *h <= 0 || *l <= 0 || c <= 0) return 1;

    double body_hi = o > c ? o : c;
    double body_lo = o < c ? o : c;

    if(body_lo < body_hi * 0.9) return 1;
    if(*h < body_hi * 0.999 || *l > body_lo * 1.001) return 1;
    if(*l < *h * 0.9) return 1;

    if(*h < body_hi) *h = body_hi;
    if(*l > body_lo) *l = body_lo;
    return 0;
}

static int has_ext(const char *path, const char *ext){
    size_t n = strlen(path), e = strlen(ext);
    return n >= e && strcmp(path + n - e, ext) == 0;
}

static char *bin_path_for(const char *path){
    size_t n = strlen(path);
    if (has_ext(path, ".json")) n -= 5;
    char *p = malloc(n + 5);
    if (!p) return NULL;
    memcpy(p, path, n);
    strcpy(p + n, ".bin");
    return p;
}

static FILE *open_sized(const char *path, long *size){
    FILE *file = fopen(path, "rb");
    if (!file) { perror(path); return NULL; }
    if (fseek(file, 0, SEEK_END) != 0 || (*size = ftell(file)) < 0) {
        perror(path);
        fclose(file);
        return NULL;
    }
    rewind(file);
    return file;
}

#define COLUMNS 6
#define BIN_MAGIC "ZBTC"
#define BIN_VERSION 2

typedef struct {
    char magic[4];
    uint32_t version;
    uint64_t count;
} bin_header;

_Static_assert(sizeof(bin_header) == 16, "bin_header must have no padding");

static void set_columns(struct data *d, uint32_t stride){
    d->t = d->buf;
    d->o = d->t + stride;
    d->h = d->o + stride;
    d->l = d->h + stride;
    d->c = d->l + stride;
    d->v = d->c + stride;
}

int alloc_data(struct data *d, uint32_t count){
    d->buf = malloc(sizeof(double) * COLUMNS * (count ? count : 1));
    if (!d->buf) return 1;
    d->length = count;
    d->level = LEVEL_OHLC;
    set_columns(d, count);
    return 0;
}

struct data data_slice(const struct data *d, uint32_t from, uint32_t to){
    struct data s = *d;
    s.buf = NULL;
    s.length = to - from;
    s.warmup = d->warmup + from;
    s.t += from; s.o += from; s.h += from;
    s.l += from; s.c += from; s.v += from;
    return s;
}

void free_data(struct data *d){
    free(d->buf);
    d->buf = NULL;
    d->length = 0;
}

int write_bin(const char *path, const struct data *d){
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return 1; }

    bin_header hdr = { .version = BIN_VERSION, .count = d->length };
    memcpy(hdr.magic, BIN_MAGIC, 4);

    size_t doubles = (size_t)COLUMNS * d->length;
    int ok = fwrite(&hdr, sizeof hdr, 1, f) == 1
          && fwrite(d->buf, sizeof(double), doubles, f) == doubles;

    if (fclose(f) != 0 || !ok) {
        fprintf(stderr, "%s: short write\n", path);
        return 1;
    }
    return 0;
}

static int read_bin(const char *path, struct data *out){
    long size;
    FILE *file = open_sized(path, &size);
    if (!file) return 1;

    bin_header hdr;
    if (fread(&hdr, sizeof hdr, 1, file) != 1 || memcmp(hdr.magic, BIN_MAGIC, 4) != 0) {
        fprintf(stderr, "%s: not a zerobt .bin file (or an old one, regenerate it from the .json)\n", path);
        fclose(file);
        return 1;
    }
    if (hdr.version != BIN_VERSION) {
        fprintf(stderr, "%s: .bin version %u, expected %u (regenerate it from the .json)\n",
                path, hdr.version, BIN_VERSION);
        fclose(file);
        return 1;
    }

    // must be exactly header + 6 cols of count doubles
    if (hdr.count > UINT32_MAX ||
        (uint64_t)size != sizeof hdr + hdr.count * COLUMNS * sizeof(double)) {
        fprintf(stderr, "%s: size doesn't match its header (truncated?)\n", path);
        fclose(file);
        return 1;
    }

    if (alloc_data(out, (uint32_t)hdr.count)) { fclose(file); return 1; }

    size_t doubles = (size_t)COLUMNS * hdr.count;
    if (fread(out->buf, sizeof(double), doubles, file) != doubles) {
        fprintf(stderr, "%s: short read\n", path);
        free_data(out);
        fclose(file);
        return 1;
    }
    fclose(file);
    return 0;
}

static int read_json(const char *path, struct data *out){
    long size;
    FILE *file = open_sized(path, &size);
    if (!file) return 1;

    char *buffer = malloc(size + 1);
    if (!buffer) { fclose(file); return 1; }
    if (fread(buffer, 1, size, file) != (size_t)size) {
        fprintf(stderr, "%s: short read\n", path);
        free(buffer);
        fclose(file);
        return 1;
    }
    buffer[size] = '\0';
    fclose(file);

    cJSON *json = cJSON_Parse(buffer);
    free(buffer);
    if (!json) {
        printf("Invalid JSON in %s\n", path);
        return 1;
    }

    cJSON *candles = cJSON_GetObjectItem(json, "candles");
    if (!cJSON_IsArray(candles)) {
        printf("no \"candles\" array in %s\n", path);
        cJSON_Delete(json);
        return 1;
    }

    int total = cJSON_GetArraySize(candles);
    struct data data;
    if (alloc_data(&data, total)) { cJSON_Delete(json); return 1; }

    // build cols
    int i = 0, skipped = 0;
    cJSON *candle;
    cJSON_ArrayForEach(candle, candles) {
        if (cJSON_GetArraySize(candle) < 6) { skipped++; continue; }

        uint32_t t = cJSON_GetArrayItem(candle, 0)->valuedouble;
        double   o = cJSON_GetArrayItem(candle, 1)->valuedouble;
        double   h = cJSON_GetArrayItem(candle, 2)->valuedouble;
        double   l = cJSON_GetArrayItem(candle, 3)->valuedouble;
        double   c = cJSON_GetArrayItem(candle, 4)->valuedouble;
        double   v = cJSON_GetArrayItem(candle, 5)->valuedouble;

        if (bad_candle(o, &h, &l, c)) {
            if (skipped < 5)
                printf("skipping bad candle t=%u o=%g h=%g l=%g c=%g\n", t, o, h, l, c);
            skipped++;
            continue;
        }

        data.t[i] = t;
        data.v[i] = v;
        data.o[i] = o;
        data.h[i] = h;
        data.l[i] = l;
        data.c[i] = c;
        i++;
    }
    cJSON_Delete(json);
    if (skipped) printf("skipped %d bad candles (kept %d)\n", skipped, i);

    //save binary to file
    for (int col = 1; col < COLUMNS; col++) memmove(data.buf + (size_t)col * i, data.buf + (size_t)col * total, sizeof(double) * i);
    data.length = i;
    set_columns(&data, i);

    char *bin = bin_path_for(path);
    if (bin) {
        if (write_bin(bin, &data) == 0) printf("wrote %d candles to %s\n", i, bin);
        free(bin);
    }

    *out = data;
    return 0;
}

int read_data(char *path, struct data *out){
    if (has_ext(path, ".bin")) return read_bin(path, out);
    return read_json(path, out);
}
