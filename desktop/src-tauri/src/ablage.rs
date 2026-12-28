// Zwischenablage: Die Web-Seite darf nur gleich nach einem Klick kopieren. Bis ein langer Bericht zusammengestellt ist,
// ist diese Erlaubnis verfallen. Darum legt die App den Text selbst ab.
use tauri::AppHandle;

/// Text in die Zwischenablage legen. `false`: dieses System kann es nicht, dann versucht es die Web-Seite selbst.
#[tauri::command(async)]
pub fn kopieren(app: AppHandle, text: String) -> Result<bool, String> {
    #[cfg(target_os = "macos")]
    return mac::schreiben(&app, text).map(|_| true);
    #[cfg(not(target_os = "macos"))]
    {
        let _ = (app, text);
        Ok(false)
    }
}

/// Selbsttest: Was liegt gerade in der Zwischenablage?
#[cfg(feature = "selftest")]
#[tauri::command(async)]
pub fn ablage_lesen(app: AppHandle) -> Option<String> {
    #[cfg(target_os = "macos")]
    return mac::lesen(&app);
    #[cfg(not(target_os = "macos"))]
    {
        let _ = app;
        None
    }
}

#[cfg(target_os = "macos")]
mod mac {
    use objc2::{class, exception, msg_send, runtime::AnyObject};
    use std::{ffi::CString, panic::AssertUnwindSafe};
    use tauri::AppHandle;

    use crate::lock::on_main;

    unsafe fn ns(s: &str) -> *mut AnyObject {
        let c = CString::new(s).unwrap_or_default();
        msg_send![class!(NSString), stringWithUTF8String: c.as_ptr()]
    }

    pub fn schreiben(app: &AppHandle, text: String) -> Result<(), String> {
        // Ein Nullzeichen würde den Text abschneiden
        let text = text.replace('\0', "");
        let ok = on_main(app, move || {
            exception::catch(AssertUnwindSafe(|| unsafe {
                let p: *mut AnyObject = msg_send![class!(NSPasteboard), generalPasteboard];
                let _: isize = msg_send![p, clearContents];
                let ok: bool = msg_send![p, setString: ns(&text), forType: ns("public.utf8-plain-text")];
                ok
            }))
            .unwrap_or(false)
        });
        match ok {
            Some(true) => Ok(()),
            _ => Err("Zwischenablage nicht erreichbar".into()),
        }
    }

    #[cfg(feature = "selftest")]
    pub fn lesen(app: &AppHandle) -> Option<String> {
        use std::ffi::{c_char, CStr};
        on_main(app, || {
            exception::catch(AssertUnwindSafe(|| unsafe {
                let p: *mut AnyObject = msg_send![class!(NSPasteboard), generalPasteboard];
                let s: *mut AnyObject = msg_send![p, stringForType: ns("public.utf8-plain-text")];
                if s.is_null() {
                    return None;
                }
                let c: *const c_char = msg_send![s, UTF8String];
                (!c.is_null()).then(|| CStr::from_ptr(c).to_string_lossy().into_owned())
            }))
            .unwrap_or(None)
        })
        .flatten()
    }
}
