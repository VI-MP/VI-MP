//! A small window of this process, for the page helpers to take for the game's (`find_game_window`, cli/src/nui.rs).

const SWP_NOMOVE_NOZORDER_NOACTIVATE: u32 = 0x0002 | 0x0004 | 0x0010;
const WS_POPUP_VISIBLE: u32 = 0x8000_0000 | 0x1000_0000;

#[link(name = "user32")]
extern "system" {
    fn CreateWindowExW(
        ex: u32, class: *const u16, title: *const u16, style: u32, x: i32, y: i32, w: i32, h: i32,
        parent: isize, menu: isize, instance: isize, param: isize,
    ) -> isize;
    fn SetWindowPos(hwnd: isize, after: isize, x: i32, y: i32, w: i32, h: i32, flags: u32) -> i32;
}

pub struct GameWindow(isize);

impl GameWindow {
    pub fn open(w: i32, h: i32) -> GameWindow {
        let class: Vec<u16> = "STATIC\0".encode_utf16().collect();
        let hwnd = unsafe { CreateWindowExW(0, class.as_ptr(), class.as_ptr(), WS_POPUP_VISIBLE, 0, 0, w, h, 0, 0, 0, 0) };
        assert_ne!(hwnd, 0, "no window to be the game's");
        GameWindow(hwnd)
    }

    pub fn resize(&self, w: i32, h: i32) {
        assert_ne!(unsafe { SetWindowPos(self.0, 0, 0, 0, w, h, SWP_NOMOVE_NOZORDER_NOACTIVATE) }, 0);
    }
}
