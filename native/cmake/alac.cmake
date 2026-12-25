# Apple's ALAC codec, vendored unchanged in native/third_party/alac (Apache-2.0; origin, commit and file hashes in
# its PROVENANCE.txt, checked by the core_alac_provenance test).
#
# Targets:
#   aircast::alac_decoder   the decoder only; linked into the engine core (src/core/ac_alac.cpp wraps it).
#   aircast::alac_encoder   the encoder, for the tests only (round trips); defined when AIRCAST_BUILD_TESTS is ON.
#
# The upstream sources are compiled as they are, with three build settings instead of source changes:
#   - TARGET_RT_LITTLE_ENDIAN=1 on little-endian targets: EndianPortable.c only knows x86, so without it the
#     magic cookie fields are read unswapped on ARM.
#   - -fwrapv: the predictor and the bit reader rely on two's complement wrap and on left shifts of negative
#     values, which -fwrapv makes defined; the matching sanitizer checks (signed-integer-overflow, shift-base)
#     are turned off for these targets only. Every other undefined behaviour is kept out by ac_alac.cpp, which
#     validates the configuration and each frame header before the decoder sees them.
#   - no exceptions, no RTTI for the decoder: it then needs no C++ runtime library. The test-only encoder keeps
#     RTTI (it has virtual functions, and UBSan's vptr check needs their type information).
set(AIRCAST_ALAC_DIR ${AIRCAST_NATIVE_DIR}/third_party/alac CACHE INTERNAL "Vendored ALAC codec")
set(aircast_alac_codec ${AIRCAST_ALAC_DIR}/codec)

function(aircast_alac_settings target)
    # SYSTEM: our strict warnings (-Werror) never apply to the upstream headers.
    target_include_directories(${target} SYSTEM PUBLIC ${aircast_alac_codec})
    if(CMAKE_C_BYTE_ORDER STREQUAL "LITTLE_ENDIAN")
        target_compile_definitions(${target} PRIVATE TARGET_RT_LITTLE_ENDIAN=1)
    endif()
    target_compile_options(${target} PRIVATE -fwrapv -w)
    if(AIRCAST_SANITIZERS)
        target_compile_options(${target} PRIVATE -fno-sanitize=signed-integer-overflow,shift-base)
    endif()
endfunction()

add_library(aircast_alac_decoder STATIC
    ${aircast_alac_codec}/ALACDecoder.cpp
    ${aircast_alac_codec}/ALACBitUtilities.c
    ${aircast_alac_codec}/EndianPortable.c
    ${aircast_alac_codec}/ag_dec.c
    ${aircast_alac_codec}/dp_dec.c
    ${aircast_alac_codec}/matrix_dec.c
)
aircast_alac_settings(aircast_alac_decoder)
target_compile_options(aircast_alac_decoder PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions -fno-rtti>)
add_library(aircast::alac_decoder ALIAS aircast_alac_decoder)

if(AIRCAST_BUILD_TESTS)
    add_library(aircast_alac_encoder STATIC
        ${aircast_alac_codec}/ALACEncoder.cpp
        ${aircast_alac_codec}/ag_enc.c
        ${aircast_alac_codec}/dp_enc.c
        ${aircast_alac_codec}/matrix_enc.c
    )
    aircast_alac_settings(aircast_alac_encoder)
    # The encoder writes its bit stream with unaligned 32-bit accesses (ag_enc.c); harmless on the test hosts.
    if(AIRCAST_SANITIZERS)
        target_compile_options(aircast_alac_encoder PRIVATE -fno-sanitize=alignment)
    endif()
    target_link_libraries(aircast_alac_encoder PUBLIC aircast_alac_decoder)
    add_library(aircast::alac_encoder ALIAS aircast_alac_encoder)
endif()
