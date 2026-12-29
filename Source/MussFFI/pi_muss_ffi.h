#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_WIN32)
#  if defined(PI_MUSS_FFI_EXPORTS)
#    define PI_MUSS_API __declspec(dllexport)
#  else
#    define PI_MUSS_API __declspec(dllimport)
#  endif
#else
#  define PI_MUSS_API
#endif

/* Returns static UTF-8 version string of the linked Muss compiler crate. */
PI_MUSS_API const char* pi_muss_version(void);

/* Runs real muss::lexer -> muss::parser -> muss::types::check -> muss::macc::analyze
 * in-process over Rust FFI.
 * Returns 1 if clean (0 errors), 0 if errors/diagnostics failed.
 * Caller must free *out_report via pi_muss_free_string(). */
PI_MUSS_API int32_t pi_muss_check_source(
    const char* source_utf8,
    const char* path_utf8,
    char** out_report,
    uint32_t* out_score,
    uint32_t* out_errors,
    uint32_t* out_warnings);

/* Compiles Muss source in-memory to LLVM 19 IR over Rust FFI.
 * opt_level: 0=Boost0, 1=Boost1, 2=Boost2, 3=Overboost.
 * Returns 1 on success (caller frees *out_ir), 0 on failure (caller frees *out_error). */
PI_MUSS_API int32_t pi_muss_emit_llvm_ir(
    const char* source_utf8,
    const char* path_utf8,
    int32_t opt_level,
    char** out_ir,
    char** out_error);

/* Compiles Muss source in-memory to C11 source over Rust FFI.
 * Returns 1 on success (caller frees *out_c), 0 on failure (caller frees *out_error). */
PI_MUSS_API int32_t pi_muss_emit_c(
    const char* source_utf8,
    const char* path_utf8,
    int32_t opt_level,
    char** out_c,
    char** out_error);

/* Frees any UTF-8 string allocated by pi_muss_* functions. */
PI_MUSS_API void pi_muss_free_string(char* ptr);

#ifdef __cplusplus
}
#endif
