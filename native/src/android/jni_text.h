/*
 * Text conversions for the JNI bridge. JNI's *StringUTF* calls use "modified UTF-8" (surrogate pairs encoded one
 * by one, NUL as C0 80), which is not the UTF-8 the engine speaks: a client name with an emoji would abort under
 * CheckJNI. The bridge goes through UTF-16 (NewString / GetStringChars) with these converters instead.
 * Malformed input (bad or overlong sequences, encoded surrogates, lone surrogates) becomes U+FFFD. Pure C.
 */
#ifndef AIRCAST_ANDROID_JNI_TEXT_H
#define AIRCAST_ANDROID_JNI_TEXT_H

#include <stddef.h>
#include <stdint.h>

/*
 * Converts len bytes of UTF-8 to UTF-16. Writes at most capacity units (never a half surrogate pair) and returns
 * the number of units the whole text needs; out may be NULL with capacity 0 to measure.
 */
size_t ac_utf8_to_utf16(const char *in, size_t len, uint16_t *out, size_t capacity);

/*
 * Converts len UTF-16 units to UTF-8 and NUL-terminates out (when capacity > 0). Never cuts a character: stops
 * before the first one that does not fit. Returns the bytes written, NUL excluded.
 */
size_t ac_utf16_to_utf8(const uint16_t *in, size_t len, char *out, size_t capacity);

#endif
