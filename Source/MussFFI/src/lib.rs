use std::ffi::{CStr, CString};
use std::os::raw::c_char;
use std::path::Path;

use muss::driver;
use muss::loader;
use muss::macc;
use muss::optimize::OptLevel;
use muss::types;

fn to_c_string(s: String) -> *mut c_char {
    match CString::new(s) {
        Ok(cs) => cs.into_raw(),
        Err(_) => CString::new("(string contained interior NUL byte)")
            .unwrap()
            .into_raw(),
    }
}

unsafe fn read_c_str<'a>(ptr: *const c_char) -> Result<&'a str, &'static str> {
    if ptr.is_null() {
        return Err("null string pointer passed to pi_muss_ffi");
    }
    CStr::from_ptr(ptr)
        .to_str()
        .map_err(|_| "invalid UTF-8 string passed to pi_muss_ffi")
}

fn map_opt_level(level: i32) -> OptLevel {
    match level {
        0 => OptLevel::Boost0,
        2 => OptLevel::Boost2,
        3 => OptLevel::Overboost,
        _ => OptLevel::Boost1,
    }
}

#[no_mangle]
pub extern "C" fn pi_muss_version() -> *const c_char {
    static VERSION: &[u8] = b"muss 0.5.0 (Rust FFI)\0";
    VERSION.as_ptr() as *const c_char
}

#[no_mangle]
pub unsafe extern "C" fn pi_muss_check_source(
    source_utf8: *const c_char,
    path_utf8: *const c_char,
    out_report: *mut *mut c_char,
    out_score: *mut u32,
    out_errors: *mut u32,
    out_warnings: *mut u32,
) -> i32 {
    if !out_report.is_null() {
        *out_report = std::ptr::null_mut();
    }
    if !out_score.is_null() {
        *out_score = 0;
    }
    if !out_errors.is_null() {
        *out_errors = 0;
    }
    if !out_warnings.is_null() {
        *out_warnings = 0;
    }

    let source = match read_c_str(source_utf8) {
        Ok(s) => s,
        Err(e) => {
            if !out_report.is_null() {
                *out_report = to_c_string(e.to_string());
            }
            if !out_errors.is_null() {
                *out_errors = 1;
            }
            return 0;
        }
    };
    let path_str = read_c_str(path_utf8).unwrap_or("script.muss");
    let path = Path::new(path_str);

    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        let program = match loader::load_program(source, path) {
            Ok(p) => p,
            Err(e) => {
                if !out_report.is_null() {
                    *out_report = to_c_string(format!("Parse error: {}", e));
                }
                if !out_errors.is_null() {
                    *out_errors = 1;
                }
                return 0;
            }
        };

        let type_info = match types::check(&program) {
            Ok(ti) => ti,
            Err(e) => {
                if !out_report.is_null() {
                    *out_report = to_c_string(format!("Type error: {}", e));
                }
                if !out_errors.is_null() {
                    *out_errors = 1;
                }
                return 0;
            }
        };

        let report = macc::analyze(&program, &type_info, path);
        let errors = report.error_count() as u32;
        let warnings = report.warning_count() as u32;
        let score = report.score();

        if !out_score.is_null() {
            *out_score = score;
        }
        if !out_errors.is_null() {
            *out_errors = errors;
        }
        if !out_warnings.is_null() {
            *out_warnings = warnings;
        }
        if !out_report.is_null() {
            *out_report = to_c_string(report.format_human(false));
        }

        if errors == 0 { 1 } else { 0 }
    }));

    match result {
        Ok(code) => code,
        Err(_) => {
            if !out_report.is_null() {
                *out_report = to_c_string("Internal Muss compiler panic while checking script.".to_string());
            }
            if !out_errors.is_null() {
                *out_errors = 1;
            }
            0
        }
    }
}

fn parse_env_deps() -> Vec<(String, std::path::PathBuf)> {
    let mut deps = Vec::new();
    let sep = if cfg!(windows) { ';' } else { ':' };
    if let Ok(val) = std::env::var("MUSS_DEP_PATHS") {
        for entry in val.split(sep) {
            let trimmed = entry.trim();
            if let Some((name, path)) = trimmed.split_once('=') {
                deps.push((name.trim().to_string(), std::path::PathBuf::from(path.trim())));
            }
        }
    }
    deps
}

#[no_mangle]
pub unsafe extern "C" fn pi_muss_emit_llvm_ir(
    source_utf8: *const c_char,
    path_utf8: *const c_char,
    opt_level: i32,
    out_ir: *mut *mut c_char,
    out_error: *mut *mut c_char,
) -> i32 {
    if !out_ir.is_null() {
        *out_ir = std::ptr::null_mut();
    }
    if !out_error.is_null() {
        *out_error = std::ptr::null_mut();
    }

    let source = match read_c_str(source_utf8) {
        Ok(s) => s,
        Err(e) => {
            if !out_error.is_null() {
                *out_error = to_c_string(e.to_string());
            }
            return 0;
        }
    };
    let path_str = read_c_str(path_utf8).unwrap_or("script.muss");
    let path = Path::new(path_str);
    let deps = parse_env_deps();

    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        match driver::compile_source_to_llvm_ir(source, path, map_opt_level(opt_level), false, &deps) {
            Ok((ir, _, _, _)) => {
                if !out_ir.is_null() {
                    *out_ir = to_c_string(ir);
                }
                1
            }
            Err(e) => {
                if !out_error.is_null() {
                    *out_error = to_c_string(e);
                }
                0
            }
        }
    }));
    match result {
        Ok(code) => code,
        Err(_) => {
            if !out_error.is_null() {
                *out_error = to_c_string("Internal Muss compiler panic while emitting LLVM IR.".to_string());
            }
            0
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn pi_muss_emit_c(
    source_utf8: *const c_char,
    path_utf8: *const c_char,
    opt_level: i32,
    out_c: *mut *mut c_char,
    out_error: *mut *mut c_char,
) -> i32 {
    if !out_c.is_null() {
        *out_c = std::ptr::null_mut();
    }
    if !out_error.is_null() {
        *out_error = std::ptr::null_mut();
    }

    let source = match read_c_str(source_utf8) {
        Ok(s) => s,
        Err(e) => {
            if !out_error.is_null() {
                *out_error = to_c_string(e.to_string());
            }
            return 0;
        }
    };
    let path_str = read_c_str(path_utf8).unwrap_or("script.muss");
    let path = Path::new(path_str);

    let result = std::panic::catch_unwind(std::panic::AssertUnwindSafe(|| {
        match driver::compile_source_to_c(source, path, map_opt_level(opt_level), false) {
            Ok((c_src, _, _, _)) => {
                if !out_c.is_null() {
                    *out_c = to_c_string(c_src);
                }
                1
            }
            Err(e) => {
                if !out_error.is_null() {
                    *out_error = to_c_string(e);
                }
                0
            }
        }
    }));
    match result {
        Ok(code) => code,
        Err(_) => {
            if !out_error.is_null() {
                *out_error = to_c_string("Internal Muss compiler panic while emitting C.".to_string());
            }
            0
        }
    }
}

#[no_mangle]
pub unsafe extern "C" fn pi_muss_free_string(ptr: *mut c_char) {
    if !ptr.is_null() {
        let _ = CString::from_raw(ptr);
    }
}
