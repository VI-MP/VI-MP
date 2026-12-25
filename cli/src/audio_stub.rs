#[derive(Debug, Clone, PartialEq)]
pub struct Device {
    pub id: String,
    pub name: String,
    pub default: bool,
}

const UNAVAILABLE: &str = "the launcher cannot test the microphone or speakers on Linux: use the F2 menu in the game";

pub fn devices(_input: bool) -> Vec<Device> {
    Vec::new()
}

pub struct MicTest;

impl MicTest {
    pub fn start(_input: &str, _output: &str, _monitor: bool, _gain: f32, _level: Box<dyn Fn(f32) + Send>) -> Result<MicTest, String> {
        Err(UNAVAILABLE.to_string())
    }
}

pub fn play_test(_output: &str) -> Result<(), String> {
    Err(UNAVAILABLE.to_string())
}

pub fn meter(rms: f32) -> f32 {
    if rms <= 0.0 {
        return 0.0;
    }
    ((20.0 * rms.log10() + 54.0) / 48.0).clamp(0.0, 1.0)
}
