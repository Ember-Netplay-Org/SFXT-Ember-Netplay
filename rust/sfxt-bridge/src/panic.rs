//! The bridge's panic hook (package CR): a panic, in `main` or in any task, writes a minidump of
//! this process and a note beside it in the reports' pending folder, then says so on stderr in
//! one line, which the sidecar reads with the bridge's output (it merges stderr into it):
//!
//! ```text
//! PANIC <dump path>|- thread '<name>' at <file>:<line>:<col>: <message>
//! ```
//!
//! The sidecar then sends the dump to Bugsink (Reports.cxx SendPending); without a sidecar (a hub
//! started by hand) the next game start in that data folder does. The dump is written here because
//! the sidecar is a 32-bit process and cannot dump this 64-bit one. The default hook runs after
//! (its message and, with RUST_BACKTRACE, its backtrace), so a panic still ends as it did.
//!
//! The pending folder: `SFXT_REPORTS_PENDING` (the sidecar sets it once its reports are up), else
//! `<SFXT_DATA_DIR, else %APPDATA%\sfxt>\reports\pending` (I11); none with `SFXT_REPORTS=0`.
//!
//! `SFXT_CRASH_TEST=bridge-panic|bridge-exit` (I11): the bridge panics, or exits with 3, as it
//! starts; the crash self-tests use it.

use std::panic::PanicHookInfo;
use std::path::PathBuf;

/// The one-line form of a panic, as the hook prints it after `PANIC <dump>`.
pub fn describe(thread: Option<&str>, location: Option<(&str, u32, u32)>, message: &str) -> String {
    let at = match location {
        Some((file, line, col)) => format!("{file}:{line}:{col}"),
        None => "?".to_string(),
    };
    let message = message.replace(['\r', '\n'], " ");
    format!("thread '{}' at {at}: {message}", thread.unwrap_or("?"))
}

/// The panic's message: its `&str` or `String` payload.
fn message_of(info: &PanicHookInfo<'_>) -> String {
    let payload = info.payload();
    if let Some(s) = payload.downcast_ref::<&str>() {
        (*s).to_string()
    } else if let Some(s) = payload.downcast_ref::<String>() {
        s.clone()
    } else {
        "(not a string)".to_string()
    }
}

/// Where the dump goes, from the environment (see the module's top).
pub fn pending_dir(pending: Option<String>, data_dir: Option<String>, app_data: Option<String>) -> Option<PathBuf> {
    if let Some(dir) = pending.filter(|d| !d.is_empty()) {
        return Some(PathBuf::from(dir));
    }
    let data = match data_dir.filter(|d| !d.is_empty()) {
        Some(dir) => PathBuf::from(dir),
        None => PathBuf::from(app_data.filter(|d| !d.is_empty())?).join("sfxt"),
    };
    Some(data.join("reports").join("pending"))
}

/// A JSON string's body (the note beside the dump).
pub fn json_escape(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    for c in text.chars() {
        match c {
            '"' => out.push_str("\\\""),
            '\\' => out.push_str("\\\\"),
            c if (c as u32) < 0x20 => out.push_str(&format!("\\u{:04x}", c as u32)),
            c => out.push(c),
        }
    }
    out
}

/// The note the sidecar reads beside a pending dump (as xlive/core/CrashDump.hxx writes it).
pub fn note(kind: &str, text: &str) -> String {
    format!(
        "{{\"kind\":\"{}\",\"text\":\"{}\",\"release\":\"sfxt-bridge@{}\",\"process\":\"sfxt-bridge.exe\"}}\n",
        json_escape(kind),
        json_escape(text),
        env!("CARGO_PKG_VERSION")
    )
}

#[cfg(windows)]
mod dump {
    use std::ffi::c_void;
    use std::fs::File;
    use std::os::windows::io::AsRawHandle;
    use std::path::Path;

    // MiniDumpNormal | WithThreadInfo | WithUnloadedModules | WithIndirectlyReferencedMemory |
    // WithProcessThreadData, as CrashDump.hxx writes the C++ side's.
    const DUMP_TYPE: u32 = 0x0000_1000 | 0x0000_0020 | 0x0000_0040 | 0x0000_0100;

    #[link(name = "dbghelp")]
    extern "system" {
        fn MiniDumpWriteDump(
            process: *mut c_void,
            process_id: u32,
            file: *mut c_void,
            dump_type: u32,
            exception: *const c_void,
            user_stream: *const c_void,
            callback: *const c_void,
        ) -> i32;
    }
    #[link(name = "kernel32")]
    extern "system" {
        fn GetCurrentProcess() -> *mut c_void;
    }

    /// A dump of this process, from a thread of its own (MiniDumpWriteDump cannot walk the thread
    /// that calls it): the panicking thread waits in the hook meanwhile, its stack in the dump.
    pub fn write(path: &Path) -> bool {
        let Ok(file) = File::create(path) else { return false };
        let handle = file.as_raw_handle() as usize;
        let written = std::thread::spawn(move || unsafe {
            MiniDumpWriteDump(
                GetCurrentProcess(),
                std::process::id(),
                handle as *mut c_void,
                DUMP_TYPE,
                std::ptr::null(),
                std::ptr::null(),
                std::ptr::null(),
            ) != 0
        })
        .join()
        .unwrap_or(false);
        drop(file);
        if !written {
            let _ = std::fs::remove_file(path);
        }
        written
    }
}

#[cfg(not(windows))]
mod dump {
    pub fn write(_: &std::path::Path) -> bool {
        false
    }
}

/// Installs the hook (main, first thing).
pub fn install() {
    let default = std::panic::take_hook();
    std::panic::set_hook(Box::new(move |info| {
        let thread = std::thread::current();
        let text = describe(
            thread.name(),
            info.location().map(|l| (l.file(), l.line(), l.column())),
            &message_of(info),
        );
        // SFXT_REPORTS=0 (I11): no reports, so no dump for one.
        let off = std::env::var("SFXT_REPORTS").is_ok_and(|v| v.starts_with('0'));
        let dir = pending_dir(
            std::env::var("SFXT_REPORTS_PENDING").ok(),
            std::env::var("SFXT_DATA_DIR").ok(),
            std::env::var("APPDATA").ok(),
        )
        .filter(|_| !off);
        let mut said = String::from("-");
        if let Some(dir) = dir {
            let _ = std::fs::create_dir_all(&dir);
            let stamp = std::time::SystemTime::now()
                .duration_since(std::time::UNIX_EPOCH)
                .map(|d| d.as_millis())
                .unwrap_or(0);
            let name = format!("bridge-panic.{}.{stamp}", std::process::id());
            let dump = dir.join(format!("{name}.dmp"));
            let json = dir.join(format!("{name}.json"));
            if dump::write(&dump) {
                said = dump.display().to_string();
            }
            let _ = std::fs::write(&json, note("bridge panic", &text));
        }
        eprintln!("PANIC {said} {text}");
        default(info);
    }));
}

/// `SFXT_CRASH_TEST` for the bridge (see the module's top), before anything else runs.
pub fn self_test(kind: Option<String>) {
    match kind.as_deref() {
        Some("bridge-panic") => panic!("SFXT_CRASH_TEST=bridge-panic"),
        Some("bridge-exit") => {
            eprintln!("SFXT_CRASH_TEST=bridge-exit: exiting with 3");
            std::process::exit(3);
        }
        _ => {}
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn describes_a_panic_on_one_line() {
        assert_eq!(
            describe(Some("main"), Some(("src/net.rs", 12, 5)), "bad\nseat"),
            "thread 'main' at src/net.rs:12:5: bad seat"
        );
        assert_eq!(describe(None, None, "x"), "thread '?' at ?: x");
    }

    #[test]
    fn pending_dir_follows_the_data_dir_rule() {
        assert_eq!(
            pending_dir(Some(r"C:\p".into()), Some(r"D:\d".into()), None),
            Some(PathBuf::from(r"C:\p"))
        );
        assert_eq!(
            pending_dir(None, Some(r"D:\d".into()), Some(r"C:\a".into())),
            Some(PathBuf::from(r"D:\d").join("reports").join("pending"))
        );
        assert_eq!(
            pending_dir(Some(String::new()), None, Some(r"C:\a".into())),
            Some(PathBuf::from(r"C:\a").join("sfxt").join("reports").join("pending"))
        );
        assert_eq!(pending_dir(None, None, None), None);
    }

    #[test]
    fn note_is_json() {
        let n = note("bridge panic", "thread 'a' at \"x\\y\": z");
        let v: serde_json::Value = serde_json::from_str(&n).unwrap();
        assert_eq!(v["kind"], "bridge panic");
        assert_eq!(v["text"], "thread 'a' at \"x\\y\": z");
        assert_eq!(v["process"], "sfxt-bridge.exe");
    }
}
