/*
 * imgdiff: compare two PNG images pixel by pixel (used by the golden screenshot tests).
 *
 *   imgdiff <expected.png> <actual.png> [diff.png]
 *
 * Exit code 0 when the decoded RGB pixels are identical, 1 when they differ, 2 on errors.
 * When they differ and diff.png is given, it is written: the expected image darkened, with
 * every differing pixel in bright red. File bytes are not compared, so different libpng/zlib
 * versions encoding the same pixels still match.
 */
#include <png.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char *load_rgb(const char *filename, png_uint_32 *w, png_uint_32 *h) {
    png_image image;
    memset(&image, 0, sizeof(image));
    image.version = PNG_IMAGE_VERSION;
    if(!png_image_begin_read_from_file(&image, filename)) {
        fprintf(stderr, "imgdiff: cannot read %s: %s\n", filename, image.message);
        return NULL;
    }
    image.format = PNG_FORMAT_RGB;
    unsigned char *pixels = malloc(PNG_IMAGE_SIZE(image));
    if(pixels == NULL || !png_image_finish_read(&image, NULL, pixels, 0, NULL)) {
        fprintf(stderr, "imgdiff: cannot decode %s: %s\n", filename, image.message);
        png_image_free(&image);
        free(pixels);
        return NULL;
    }
    *w = image.width;
    *h = image.height;
    return pixels;
}

int main(int argc, char *argv[]) {
    if(argc < 3 || argc > 4) {
        fprintf(stderr, "Usage: imgdiff <expected.png> <actual.png> [diff.png]\n");
        return 2;
    }
    png_uint_32 ew, eh, aw, ah;
    unsigned char *expected = load_rgb(argv[1], &ew, &eh);
    unsigned char *actual = load_rgb(argv[2], &aw, &ah);
    if(expected == NULL || actual == NULL) {
        free(expected);
        free(actual);
        return 2;
    }
    if(ew != aw || eh != ah) {
        printf("imgdiff: size differs: expected %ux%u, actual %ux%u\n", (unsigned)ew, (unsigned)eh, (unsigned)aw,
               (unsigned)ah);
        free(expected);
        free(actual);
        return 1;
    }

    size_t count = (size_t)ew * eh;
    size_t differing = 0;
    int max_delta = 0;
    long min_x = -1, min_y = -1, max_x = -1, max_y = -1;
    for(size_t i = 0; i < count; i++) {
        int delta = 0;
        for(int c = 0; c < 3; c++) {
            int d = abs((int)expected[i * 3 + c] - (int)actual[i * 3 + c]);
            delta = d > delta ? d : delta;
        }
        if(delta == 0) {
            continue;
        }
        differing++;
        max_delta = delta > max_delta ? delta : max_delta;
        long x = (long)(i % ew), y = (long)(i / ew);
        min_x = (min_x < 0 || x < min_x) ? x : min_x;
        min_y = (min_y < 0 || y < min_y) ? y : min_y;
        max_x = x > max_x ? x : max_x;
        max_y = y > max_y ? y : max_y;
    }

    if(differing == 0) {
        printf("imgdiff: identical (%ux%u)\n", (unsigned)ew, (unsigned)eh);
        free(expected);
        free(actual);
        return 0;
    }

    printf("imgdiff: %zu of %zu pixels differ (max channel delta %d), region x %ld-%ld, y %ld-%ld\n", differing, count,
           max_delta, min_x, max_x, min_y, max_y);
    if(argc == 4) {
        unsigned char *diff = malloc(count * 3);
        for(size_t i = 0; diff != NULL && i < count; i++) {
            bool same = memcmp(&expected[i * 3], &actual[i * 3], 3) == 0;
            for(int c = 0; c < 3; c++) {
                diff[i * 3 + c] = same ? (unsigned char)(expected[i * 3 + c] / 4) : (c == 0 ? 255 : 0);
            }
        }
        png_image out;
        memset(&out, 0, sizeof(out));
        out.version = PNG_IMAGE_VERSION;
        out.width = ew;
        out.height = eh;
        out.format = PNG_FORMAT_RGB;
        if(diff == NULL || !png_image_write_to_file(&out, argv[3], 0, diff, 0, NULL)) {
            fprintf(stderr, "imgdiff: cannot write %s\n", argv[3]);
        } else {
            printf("imgdiff: diff image written to %s\n", argv[3]);
        }
        free(diff);
    }
    free(expected);
    free(actual);
    return 1;
}
