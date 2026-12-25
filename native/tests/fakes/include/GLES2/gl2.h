/*
 * Fake of the NDK's <GLES2/gl2.h> for host tests: same names, values and signatures as the real header (the subset
 * the Android adapters use), implemented by native/tests/fakes/fake_ndk.c.
 */
#ifndef FAKE_GLES2_GL2_H
#define FAKE_GLES2_GL2_H

#ifdef __cplusplus
extern "C" {
#endif

typedef float GLfloat;
typedef unsigned int GLbitfield;

#define GL_COLOR_BUFFER_BIT 0x00004000

void glClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha);
void glClear(GLbitfield mask);

#ifdef __cplusplus
}
#endif

#endif
