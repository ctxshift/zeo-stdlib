#define FFC_IMPL
#include "ffc.h"
#include "ryu/ryu.h"
#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

enum {
    ZFLOAT_OK = 0,
    ZFLOAT_EMPTY = 1,
    ZFLOAT_INVALID = 2,
    ZFLOAT_OVERFLOW = 3,
    ZFLOAT_UNDERFLOW = 4,
    ZFLOAT_CAPACITY = 5,
    ZFLOAT_NONFINITE = 6
};
typedef struct { double value; int32_t code; } ZParseF64;
typedef struct { float value; int32_t code; } ZParseF32;
typedef struct { uintptr_t length; int32_t code; } ZFloatFormat;

static ffc_parse_options decimal_options(void) {
    ffc_parse_options options = ffc_parse_options_default();
    options.format |= FFC_FORMAT_FLAG_NO_INFNAN | FFC_FORMAT_FLAG_ALLOW_LEADING_PLUS;
    return options;
}

static int32_t parse_status(ffc_result parsed, const char *input, uintptr_t length,
                            double value) {
    if (length == 0) return ZFLOAT_EMPTY;
    if (parsed.ptr != input + length) return ZFLOAT_INVALID;
    if (parsed.outcome == FFC_OUTCOME_INVALID_INPUT) return ZFLOAT_INVALID;
    if (parsed.outcome == FFC_OUTCOME_OUT_OF_RANGE)
        return isinf(value) ? ZFLOAT_OVERFLOW : ZFLOAT_UNDERFLOW;
    return ZFLOAT_OK;
}

ZParseF64 zcore_parse_f64(const uint8_t *input, uintptr_t length) {
    if (length == 0) return (ZParseF64){0, ZFLOAT_EMPTY};
    if (!input || length > INT_MAX) return (ZParseF64){0, ZFLOAT_INVALID};
    double value = 0;
    ffc_result parsed = ffc_from_chars_double_options(
        (const char *)input, (const char *)input + length, &value, decimal_options());
    return (ZParseF64){value, parse_status(parsed, (const char *)input, length, value)};
}

ZParseF32 zcore_parse_f32(const uint8_t *input, uintptr_t length) {
    if (length == 0) return (ZParseF32){0, ZFLOAT_EMPTY};
    if (!input || length > INT_MAX) return (ZParseF32){0, ZFLOAT_INVALID};
    float value = 0;
    ffc_result parsed = ffc_from_chars_float_options(
        (const char *)input, (const char *)input + length, &value, decimal_options());
    return (ZParseF32){value, parse_status(parsed, (const char *)input, length, value)};
}

ZFloatFormat zcore_format_f64(double value, uint8_t *output, uintptr_t capacity) {
    if (!isfinite(value)) return (ZFloatFormat){0, ZFLOAT_NONFINITE};
    char buffer[32];
    int length = d2s_buffered_n(value, buffer);
    if ((uintptr_t)length > capacity) return (ZFloatFormat){(uintptr_t)length, ZFLOAT_CAPACITY};
    memcpy(output, buffer, (size_t)length);
    return (ZFloatFormat){(uintptr_t)length, ZFLOAT_OK};
}

ZFloatFormat zcore_format_f32(float value, uint8_t *output, uintptr_t capacity) {
    if (!isfinite(value)) return (ZFloatFormat){0, ZFLOAT_NONFINITE};
    char buffer[32];
    int length = f2s_buffered_n(value, buffer);
    if ((uintptr_t)length > capacity) return (ZFloatFormat){(uintptr_t)length, ZFLOAT_CAPACITY};
    memcpy(output, buffer, (size_t)length);
    return (ZFloatFormat){(uintptr_t)length, ZFLOAT_OK};
}
