//! The resources' pages as pictures for the game, in a real `vimp nui` (WebView2). Ignored: GitHub's machines refuse
//! Windows' capture. On a PC: `cargo test -p vimp --test nui_capture -- --ignored`. Windows only.
#![cfg(windows)]

mod game_window;
mod nui_helper;
use game_window::GameWindow;
use nui_helper::Helper;

// The kinds of cli/src/nui.rs.
const TO_FILE: u8 = 1;
const TO_PAGE: u8 = 2;
const TO_DROP: u8 = 3;
const FROM_HELLO: u8 = 11;
const FROM_LOG: u8 = 13;
const FROM_SURFACE: u8 = 15;

/// The picture's size, once the helper has one of that size. Panics if it gives way to the window mode.
fn pictured(h: &mut Helper, size: (&str, &str)) {
    loop {
        let (kind, f) = h.next_of(&[FROM_SURFACE, FROM_LOG]);
        if kind == FROM_SURFACE && (f[1].as_str(), f[2].as_str()) == size {
            return;
        }
        assert!(kind == FROM_SURFACE || !f[1].contains("NUI switched to"), "{}", f[1]);
    }
}

#[test]
#[ignore = "needs Windows' capture"]
fn pages_are_captured_and_stay_so() {
    let game = GameWindow::open(640, 360);
    let mut h = Helper::start("capture", &[]);
    h.next(FROM_HELLO);
    h.send(TO_FILE, &["hud", "index.html", "<body style='background:#204060'>"]);
    h.send(TO_PAGE, &["hud", "index.html"]);
    pictured(&mut h, ("640", "360"));
    // The pictures keep coming once the window has left the taskbar: one of the new size.
    game.resize(800, 450);
    pictured(&mut h, ("800", "450"));
    // Also when the last page is closed and one is opened again.
    h.send(TO_DROP, &["hud"]);
    std::thread::sleep(std::time::Duration::from_millis(500));
    h.send(TO_FILE, &["hud", "index.html", "<body style='background:#604020'>"]);
    h.send(TO_PAGE, &["hud", "index.html"]);
    game.resize(640, 360);
    pictured(&mut h, ("640", "360"));
}
