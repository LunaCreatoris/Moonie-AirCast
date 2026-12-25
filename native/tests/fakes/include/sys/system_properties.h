/* Fake of the NDK's <sys/system_properties.h> for host tests, implemented by native/tests/fakes/fake_ndk.c. */
#ifndef FAKE_SYS_SYSTEM_PROPERTIES_H
#define FAKE_SYS_SYSTEM_PROPERTIES_H

#ifdef __cplusplus
extern "C" {
#endif

#define PROP_VALUE_MAX 92

/* Copies the property's value into value (PROP_VALUE_MAX bytes) and returns its length; "" and 0 when unset. */
int __system_property_get(const char *name, char *value);

#ifdef __cplusplus
}
#endif

#endif
