//! Sprite sheets of resource pages (world anchors, docs/NUI.md): where each sheet lies in the captured picture.
//!
//! A name tag moved by a page arrives several frames after the camera turned: the script's message, the page's own
//! frame, the capture and the copy all come first. With world anchors the page draws the tag once, at a fixed place,
//! and vimp.asi moves that piece of the picture itself in every frame of the game (client/nui_anchor.h). That fixed
//! place must not be on the screen: a sheet is a second page of the resource, in a strip of the captured window below
//! the part the game's client area shows. Only in the in-game mode; without a sheet the window is as big as the
//! client area, as before.

/// Pixels between the view and the first sheet, and between sheets: bilinear filtering never reaches a neighbour.
pub const GAP: u32 = 8;
/// The side a picture may have (client/nui.cpp refuses bigger ones).
pub const MAX_SIDE: u32 = 16384;
pub const MAX_SHEETS: usize = 16;

/// A sheet a resource asked for: CSS pixels of its page.
#[derive(Debug, Clone, PartialEq)]
pub struct Sheet {
    pub res: String,
    pub path: String,
    pub width: f64,
    pub height: f64,
}

/// A sheet's place in the picture, in pixels.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct Placed {
    pub res: String,
    pub x: u32,
    pub y: u32,
    pub w: u32,
    pub h: u32,
}

#[derive(Debug, Clone, PartialEq, Default)]
pub struct Layout {
    /// The whole picture.
    pub width: u32,
    pub height: u32,
    /// Its part shown on the screen (at the top left).
    pub view_w: u32,
    pub view_h: u32,
    pub scale: f64,
    pub placed: Vec<Placed>,
}

/// A size a resource gives: a plain number of CSS pixels, 1 to 16384.
pub fn parse_side(s: &str) -> Option<f64> {
    let v: f64 = s.parse().ok()?;
    (v.is_finite() && (1.0..=MAX_SIDE as f64).contains(&v)).then_some(v)
}

/// Puts the sheets one under another below the view, in the order asked for. One that is wider than the view, or that
/// would make all of them together taller than it (the copy of a picture costs by its size), is left out: its resource
/// is then not told its sheet is there, and does without.
pub fn layout(view_w: u32, view_h: u32, scale: f64, sheets: &[Sheet]) -> Layout {
    let scale = if scale > 0.0 { scale } else { 1.0 };
    let mut l = Layout { width: view_w, height: view_h, view_w, view_h, scale, placed: Vec::new() };
    let mut used = 0u32;
    for s in sheets.iter().take(MAX_SHEETS) {
        // The rounding keeps a sheet as wide as the view (its CSS width times the scale) in.
        let (w, h) = ((s.width * scale - 0.01).ceil() as u32, (s.height * scale - 0.01).ceil() as u32);
        if w == 0 || h == 0 || w > view_w || h > view_h - used || l.height + GAP + h > MAX_SIDE {
            continue;
        }
        used += h;
        l.placed.push(Placed { res: s.res.clone(), x: 0, y: l.height + GAP, w, h });
        l.height += GAP + h;
    }
    l
}

impl Layout {
    /// The fields of the frame vimp.asi is told it with (client/nui_anchor.h, parseLayout).
    pub fn fields(&self) -> Vec<String> {
        let mut f = vec![
            self.width.to_string(),
            self.height.to_string(),
            self.view_w.to_string(),
            self.view_h.to_string(),
            format!("{:.4}", self.scale),
        ];
        for p in &self.placed {
            f.extend([p.res.clone(), p.x.to_string(), p.y.to_string(), p.w.to_string(), p.h.to_string()]);
        }
        f
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn sheet(res: &str, width: f64, height: f64) -> Sheet {
        Sheet { res: res.into(), path: "s.html".into(), width, height }
    }

    #[test]
    fn no_sheet_leaves_the_picture_as_it_was() {
        let l = layout(1920, 1080, 1.0, &[]);
        assert_eq!((l.width, l.height, l.view_w, l.view_h), (1920, 1080, 1920, 1080));
        assert_eq!(l.fields(), ["1920", "1080", "1920", "1080", "1.0000"]);
    }

    #[test]
    fn sheets_go_below_the_view_and_never_touch() {
        let l = layout(1920, 1080, 1.0, &[sheet("a", 1920.0, 200.0), sheet("b", 300.0, 100.5)]);
        assert_eq!(l.placed[0], Placed { res: "a".into(), x: 0, y: 1088, w: 1920, h: 200 });
        assert_eq!(l.placed[1], Placed { res: "b".into(), x: 0, y: 1296, w: 300, h: 101 });
        assert_eq!((l.width, l.height), (1920, 1397));
        assert_eq!(l.fields()[5..], ["a", "0", "1088", "1920", "200", "b", "0", "1296", "300", "101"]);
    }

    #[test]
    fn css_pixels_become_the_pictures() {
        // 1440p at 125 %: the page is 2048 x 1152 CSS pixels.
        let l = layout(2560, 1440, 1.25, &[sheet("a", 2048.0, 100.0)]);
        assert_eq!((l.placed[0].w, l.placed[0].h), (2560, 125));
        // A third: rounding must not push a sheet as wide as the view out of it.
        let l = layout(1000, 1000, 1.5, &[sheet("a", 1000.0 / 1.5, 10.0)]);
        assert_eq!(l.placed[0].w, 1000);
    }

    #[test]
    fn one_that_does_not_fit_is_left_out_and_the_others_stay() {
        let l = layout(1000, 500, 1.0, &[sheet("wide", 1001.0, 10.0), sheet("a", 10.0, 400.0), sheet("tall", 10.0, 101.0), sheet("b", 10.0, 100.0)]);
        assert_eq!(l.placed.iter().map(|p| p.res.as_str()).collect::<Vec<_>>(), ["a", "b"]);
        assert_eq!(l.height, 500 + 8 + 400 + 8 + 100);
    }

    #[test]
    fn sizes_are_checked() {
        assert_eq!(parse_side("640"), Some(640.0));
        assert_eq!(parse_side("640.5"), Some(640.5));
        for bad in ["", "0", "-1", "nan", "inf", "16385", "1e9", "x"] {
            assert_eq!(parse_side(bad), None, "{bad}");
        }
    }
}
