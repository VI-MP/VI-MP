//! The picture of the resource pages: the page helper (`vimp-linux-nui`) sends changed rectangles of straight RGBA,
//! the C++ half hands them here, and each overlay frame uploads what changed into one canvas and draws it over
//! the whole window.
use pengvin_mod::overlay::Overlay;
use std::sync::Mutex;

struct Pic {
    w: u32,
    h: u32,
    rgba: Vec<u8>,
    dirty: Option<(u32, u32, u32, u32)>,
    canvas: Option<u32>,
    shown: bool,
}

static PIC: Mutex<Pic> = Mutex::new(Pic { w: 0, h: 0, rgba: Vec::new(), dirty: None, canvas: None, shown: false });

/// A new picture size (the helper was started at it): everything is dropped, a canvas of the new size is made on
/// the next frame.
#[unsafe(no_mangle)]
pub extern "C" fn vimp_nui_reset(w: u32, h: u32) {
    let mut p = PIC.lock().unwrap_or_else(|e| e.into_inner());
    p.w = w;
    p.h = h;
    p.rgba = vec![0; (w as usize) * (h as usize) * 4];
    p.dirty = None;
    p.shown = false;
    p.canvas = None;
}

/// A changed rectangle, `w * h * 4` bytes of straight RGBA. False when it does not fit the picture.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vimp_nui_pixels(x: u32, y: u32, w: u32, h: u32, data: *const u8, len: usize) -> bool {
    let mut p = PIC.lock().unwrap_or_else(|e| e.into_inner());
    let (Some(xe), Some(ye)) = (x.checked_add(w), y.checked_add(h)) else { return false };
    if data.is_null() || w == 0 || h == 0 || xe > p.w || ye > p.h || len != (w as usize) * (h as usize) * 4 {
        return false;
    }
    // SAFETY: `data` is non-null and the caller passes `len` readable bytes, checked equal to `w * h * 4`.
    let src = unsafe { std::slice::from_raw_parts(data, len) };
    let stride = p.w as usize * 4;
    for row in 0..h as usize {
        let at = (y as usize + row) * stride + x as usize * 4;
        p.rgba[at..at + w as usize * 4].copy_from_slice(&src[row * w as usize * 4..(row + 1) * w as usize * 4]);
    }
    p.dirty = Some(match p.dirty {
        None => (x, y, xe, ye),
        Some((x0, y0, x1, y1)) => (x0.min(x), y0.min(y), x1.max(xe), y1.max(ye)),
    });
    p.shown = true;
    true
}

/// No page is shown any more: the canvas stops being drawn.
#[unsafe(no_mangle)]
pub extern "C" fn vimp_nui_hide() {
    let mut p = PIC.lock().unwrap_or_else(|e| e.into_inner());
    p.shown = false;
    p.dirty = None;
    p.rgba.fill(0);
}

static TEXT: Mutex<String> = Mutex::new(String::new());
static TEXT_ON: AtomicBool = AtomicBool::new(false);
static DRAWS: AtomicU32 = AtomicU32::new(0);

#[unsafe(no_mangle)]
pub extern "C" fn vimp_nui_draws() -> u32 {
    DRAWS.load(Relaxed)
}

fn gather_text() {
    let Some(h) = crate::host::host() else { return };
    let want = WANT_KEYS.load(Acquire);
    if want != TEXT_ON.swap(want, Release) {
        h.input_ext().set_want_text(want);
        let mut dropped = String::new();
        if want {
            h.input_ext().drain_typed(&mut dropped);
        } else {
            TEXT.lock().unwrap_or_else(|e| e.into_inner()).clear();
        }
    }
    if want {
        let mut got = String::new();
        h.input_ext().drain_typed(&mut got);
        if !got.is_empty() {
            let mut t = TEXT.lock().unwrap_or_else(|e| e.into_inner());
            if t.len() < 4096 {
                t.push_str(&got);
            }
        }
    }
}

/// What was typed since the last call, UTF-8 in `out` (no terminator): the number of bytes (whole characters only).
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vimp_nui_take_text(out: *mut u8, cap: i32) -> i32 {
    if out.is_null() || cap <= 0 {
        return 0;
    }
    let mut t = TEXT.lock().unwrap_or_else(|e| e.into_inner());
    let mut n = t.len().min(cap as usize);
    while !t.is_char_boundary(n) {
        n -= 1;
    }
    // SAFETY: `out` has room for `cap` bytes and `n <= cap`.
    unsafe { std::ptr::copy_nonoverlapping(t.as_ptr(), out, n) };
    t.drain(..n);
    n as i32
}

pub fn render(o: &Overlay) {
    gather_text();
    let mut p = PIC.lock().unwrap_or_else(|e| e.into_inner());
    if p.w == 0 || p.h == 0 {
        return;
    }
    if p.canvas.is_none() {
        p.canvas = o.canvas_create(p.w, p.h);
        if p.canvas.is_some() {
            p.dirty = Some((0, 0, p.w, p.h));
        }
    }
    let Some(id) = p.canvas else { return };
    if let Some((x0, y0, x1, y1)) = p.dirty.take() {
        let stride = p.w as usize * 4;
        let (w, h) = ((x1 - x0) as usize, (y1 - y0) as usize);
        let mut part = Vec::with_capacity(w * h * 4);
        for row in 0..h {
            let at = (y0 as usize + row) * stride + x0 as usize * 4;
            part.extend_from_slice(&p.rgba[at..at + w * 4]);
        }
        o.canvas_update_rect(id, x0, y0, w as u32, h as u32, &part, (w * 4) as u32);
    }
    if p.shown {
        o.canvas_draw(id, 0.0, 0.0, o.width, o.height, [1.0, 1.0, 1.0, 1.0]);
        DRAWS.fetch_add(1, Relaxed);
    }
}

use pengvin_mod::input::Input;
use std::sync::atomic::{AtomicBool, AtomicU32, Ordering::{Acquire, Relaxed, Release}};

static WANT_MOUSE: AtomicBool = AtomicBool::new(false);
static WANT_KEYS: AtomicBool = AtomicBool::new(false);

#[derive(Default)]
struct Taps {
    buttons: u8,
    events: Vec<[i32; 3]>,
}

static TAPS: Mutex<Taps> = Mutex::new(Taps { buttons: 0, events: Vec::new() });
const MAX_EVENTS: usize = 512;

const EV_BUTTON: i32 = 1;
const EV_WHEEL: i32 = 2;
const EV_KEY: i32 = 3;

/// What a page is to be given: the mouse (buttons, wheel and the pointer) and the keys.
#[unsafe(no_mangle)]
pub extern "C" fn vimp_nui_want(mouse: bool, keys: bool) {
    WANT_MOUSE.store(mouse, Release);
    WANT_KEYS.store(keys, Release);
    let mut t = TAPS.lock().unwrap_or_else(|e| e.into_inner());
    if !mouse && !keys {
        t.events.clear();
    }
    if !mouse {
        t.buttons = 0;
    }
}

/// From the mouse callback: the buttons held (bit 0 left, 1 right, 2 middle) and the wheel notches of one sample.
pub fn tap_mouse(buttons: u8, wheel: i32) {
    if !WANT_MOUSE.load(Acquire) {
        return;
    }
    let mut t = TAPS.lock().unwrap_or_else(|e| e.into_inner());
    let changed = (t.buttons ^ buttons) & 0b111;
    for bit in 0..3 {
        if changed & (1 << bit) != 0 && t.events.len() < MAX_EVENTS {
            t.events.push([EV_BUTTON, bit + 1, i32::from(buttons & (1 << bit) != 0)]);
        }
    }
    t.buttons = buttons;
    if wheel != 0 && t.events.len() < MAX_EVENTS {
        t.events.push([EV_WHEEL, wheel, 0]);
    }
}

/// From the key callback: a Windows virtual key and whether it went down.
pub fn tap_key(vk: u8, down: bool) {
    if !WANT_KEYS.load(Acquire) {
        return;
    }
    let mut t = TAPS.lock().unwrap_or_else(|e| e.into_inner());
    if t.events.len() < MAX_EVENTS {
        t.events.push([EV_KEY, i32::from(vk), i32::from(down)]);
    }
}

/// Writes up to `cap` events as (kind, a, b) triples into `out`: kind 1 a button (a: 1 left, 2 right, 3 middle; b:
/// down), 2 the wheel (a: notches), 3 a key (a: virtual key; b: down). The number written.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vimp_nui_take_events(out: *mut i32, cap: usize) -> usize {
    if out.is_null() || cap == 0 {
        return 0;
    }
    let mut t = TAPS.lock().unwrap_or_else(|e| e.into_inner());
    let n = t.events.len().min(cap);
    for (i, ev) in t.events.drain(..n).enumerate() {
        // SAFETY: `out` holds `cap` triples, and `i < n <= cap`.
        unsafe { std::ptr::copy_nonoverlapping(ev.as_ptr(), out.add(i * 3), 3) };
    }
    n
}

/// The pointer in window pixels. False when the host has none to give.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn vimp_nui_pointer(x: *mut f32, y: *mut f32) -> bool {
    let Some(h) = crate::host::host() else { return false };
    let Some((px, py)) = Input::pointer_pos(&h.input()) else { return false };
    let (wx, wy) = window_point(px, py, h.memory_ext().output_size(), crate::host::window_size());
    if !x.is_null() && !y.is_null() {
        // SAFETY: both are non-null and the caller gives room for one f32 each.
        unsafe {
            *x = wx;
            *y = wy;
        }
    }
    true
}

/// Shows the OS cursor while a page holds the mouse, and gives it back after.
#[unsafe(no_mangle)]
pub extern "C" fn vimp_nui_cursor(visible: bool) {
    if let Some(h) = crate::host::host() {
        h.input().set_cursor_visible(visible);
    }
}

/// The host reports the pointer in pixels of the game's output frame; the overlay is drawn over the whole window,
/// where that frame is scaled to fit and centred (bars above and below, or at the sides). The pointer as the page
/// sees it, in window pixels.
fn window_point(px: f32, py: f32, frame: (u32, u32), window: (i32, i32)) -> (f32, f32) {
    let (fw, fh) = (frame.0 as f32, frame.1 as f32);
    let (ww, wh) = (window.0 as f32, window.1 as f32);
    if fw < 1.0 || fh < 1.0 || ww < 1.0 || wh < 1.0 {
        return (px, py);
    }
    let scale = (ww / fw).min(wh / fh);
    ((ww - fw * scale) / 2.0 + px * scale, (wh - fh * scale) / 2.0 + py * scale)
}

#[cfg(test)]
mod tests {
    use super::window_point;

    #[test]
    fn a_letterboxed_window_maps_the_frame_into_its_middle() {
        let (x, y) = window_point(283.0, 386.0, (1920, 1080), (946, 1032));
        assert!((x - 139.4).abs() < 0.5 && (y - 440.2).abs() < 0.5, "{x} {y}");
        assert_eq!(window_point(10.0, 20.0, (1920, 1080), (1920, 1080)), (10.0, 20.0));
        let (x, y) = window_point(960.0, 540.0, (1920, 1080), (2560, 1080));
        assert!((x - 1280.0).abs() < 0.5 && (y - 540.0).abs() < 0.5, "{x} {y}");
        assert_eq!(window_point(5.0, 6.0, (0, 0), (100, 100)), (5.0, 6.0));
    }
}
