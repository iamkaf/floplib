//! reference.rs: what ds5-native's Rust crate sends a DualSense for the example's effects,
//! held against what floplib's shells send (harness.c's output, on stdin). `check` beside this
//! file builds it against the ds5-native checkout beside floplib.
//!
//!     harness usb | reference usb
//!     harness audio 44100 | reference audio
//!
//! Each effect the example asks for (example/core.c, in floplib.h's terms) is stated again here
//! in the crate's own terms, by hand: its motors, its lights, its triggers. Its haptic waveform is
//! taken from the harness as the core made it, and played as one voice of the crate's mixer,
//! block by block, as the shells play it. The crate's `Session` makes the reports, which must
//! be the shells' byte for byte, every tick, in order. It also checks that each DualSense button
//! became the pad's button floplib.h says.
//!
//! With `audio`, USB with the controller's sound card open: the session plays no haptics of its
//! own (`SessionHaptics::External`), and each tick's waveform, upsampled by the crate's
//! `usb_audio::Upsampler` to the rate the harness opened it at, must be the shells' frames for
//! the sound card, byte for byte; the stream's layout (rate, channels, frame, the actuators'
//! channel) must be the crate's.

use std::collections::VecDeque;
use std::io::BufRead;
use std::sync::{Arc, Mutex};

use ds5_native::haptics::{Frame, RenderContext, Source, Status};
use ds5_native::protocol::bt_audio::BufferDepth;
use ds5_native::protocol::input::{REPORT_ID_USB, USB_SIZE};
use ds5_native::protocol::{Buttons, OutputState, PlayerLeds, Rgb, Rumble, TriggerEffect};
use ds5_native::protocol::usb_audio::{self, Upsampler};
use ds5_native::session::{Poll, Session, SessionHaptics};
use ds5_native::Transport;

const FRAMES: usize = 3000 / 60; // the haptic frames of one of the example's ticks
const BLOCK: usize = 32;

/// The example's effects for what the player holds, in the crate's terms.
fn effects(held: Buttons) -> OutputState {
    let a = held.contains(Buttons::CROSS);
    let mut o = OutputState::default();
    // A: the motors (heavy 0xC0, light 0x80), and the square's colour while it sounds.
    if a {
        o.rumble = Rumble { low: 0xC0, high: 0x80 };
    }
    o.lightbar = Some(if a { Rgb::new(0xFF, 0xE0, 0x70) } else { Rgb::new(0xF0, 0xF0, 0xF0) });
    // The first slot's player LEDs, as a console lights player 1's.
    o.player_leds = Some(PlayerLeds::player(1));
    let effect = |e: TriggerEffect| e.try_into().expect("a valid effect");
    if held.contains(Buttons::SQUARE) {
        // BUZZ from 0, strength 200 of 255, 30 Hz: from zone 0, amplitude 7 of 8.
        let buzz = TriggerEffect::Vibration { start: 0, amplitude: 7, frequency: 30 };
        o.left_trigger = effect(buzz);
        o.right_trigger = effect(buzz);
    } else {
        // RESIST from 64 of 255, strength 160: from zone 2, strength 6 of 8.
        o.left_trigger = effect(TriggerEffect::Feedback { start: 2, strength: 6 });
        // WEAPON from 70 to 160 of 255, strength 255: zones 2 to 6, strength 8.
        o.right_trigger = effect(TriggerEffect::Weapon { start: 2, end: 6, strength: 8 });
    }
    if held.contains(Buttons::TRIANGLE) {
        // PAD, the raw block 27 02 02 3b 05 03: the machine effect.
        o.right_trigger = effect(TriggerEffect::Machine {
            start: 1,
            end: 9,
            amplitude_a: 3,
            amplitude_b: 7,
            frequency: 5,
            period: 3,
        });
    }
    o
}

/// floplib.h's pad buttons for a DualSense's.
fn pad_buttons(held: Buttons) -> u32 {
    let map = [
        (Buttons::CROSS, 0x1000),
        (Buttons::CIRCLE, 0x2000),
        (Buttons::SQUARE, 0x4000),
        (Buttons::TRIANGLE, 0x8000),
        (Buttons::L1, 0x0100),
        (Buttons::R1, 0x0200),
        (Buttons::CREATE, 0x0020),
        (Buttons::OPTIONS, 0x0010),
        (Buttons::L3, 0x0040),
        (Buttons::R3, 0x0080),
        (Buttons::UP, 0x0001),
        (Buttons::DOWN, 0x0002),
        (Buttons::LEFT, 0x0004),
        (Buttons::RIGHT, 0x0008),
    ];
    map.iter().filter(|(b, _)| held.contains(*b)).map(|(_, v)| v).sum()
}

#[derive(Default)]
struct Feed {
    frames: VecDeque<Frame>,
    finish: bool,
}

/// The core's waveform as a source of the crate's mixer, fed a tick at a time.
struct FeedSource(Arc<Mutex<Feed>>);

impl Source for FeedSource {
    fn render(&mut self, out: &mut [Frame], _: &RenderContext) -> Status {
        let mut f = self.0.lock().unwrap();
        for o in out.iter_mut() {
            *o = f.frames.pop_front().unwrap_or([0.0; 2]);
        }
        if f.finish { Status::Finished(out.len()) } else { Status::Playing }
    }
}

fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect()
}

fn drain(s: &mut Session, out: &mut Vec<String>) {
    let mut buf = [0u8; 547];
    while let Poll::Report(n) = s.poll(&mut buf) {
        out.push(hex(&buf[..n]));
    }
}

fn main() {
    let link = std::env::args().nth(1).unwrap_or_default();
    let (bt, audio) = (link == "bt", link == "audio");
    let mut s = Session::new(if bt { Transport::Bluetooth } else { Transport::Usb });
    let mut up: Option<Upsampler> = None;
    if audio {
        s.set_haptics_mode(SessionHaptics::External);
    }
    s.set_buffer_depth(BufferDepth::Balanced); // as the shells set it
    let lines: Vec<String> = std::io::stdin().lock().lines().map(Result::unwrap).collect();

    let mut voice: Option<Arc<Mutex<Feed>>> = None;
    let mut nacc = 0usize;
    let (mut want, mut got) = (Vec::new(), Vec::new());
    let (mut tick, mut wrong, mut reports) = (0usize, 0usize, 0usize);
    let check = |tick: usize, want: &mut Vec<String>, got: &mut Vec<String>, wrong: &mut usize, reports: &mut usize| {
        if want != got {
            *wrong += 1;
            if *wrong <= 5 {
                eprintln!("tick {tick}:\n  Rust:   {want:?}\n  shells: {got:?}");
            }
        }
        *reports += got.iter().filter(|g| !g.starts_with("a ")).count();
        want.clear();
        got.clear();
    };
    let mut held = Buttons::NONE;
    for line in &lines {
        let (kind, rest) = line.split_once(' ').unwrap_or((line, ""));
        match kind {
            "i" => {
                let v: Vec<u32> = rest.split(' ').map(|x| x.parse().unwrap()).collect();
                if tick > 0 {
                    check(tick - 1, &mut want, &mut got, &mut wrong, &mut reports);
                }
                tick += 1;
                held = Buttons::NONE;
                for name_bit in 0..23 {
                    if v[0] >> name_bit & 1 != 0 {
                        held |= ds5_native_bit(name_bit);
                    }
                }
                if pad_buttons(held) != v[1] {
                    wrong += 1;
                    eprintln!("tick {}: the pad's buttons {:#x}, floplib.h says {:#x}", tick - 1, v[1], pad_buttons(held));
                }
                let mut r = [0u8; USB_SIZE];
                r[0] = REPORT_ID_USB;
                r[1 + 27..1 + 31].copy_from_slice(&v[2].to_le_bytes());
                s.handle_input(&r).unwrap();
            }
            "l" => {
                let v: Vec<u32> = rest.split(' ').map(|x| x.parse().unwrap()).collect();
                let crate_says = [
                    usb_audio::RATE,
                    usb_audio::CHANNELS as u32,
                    usb_audio::FRAME_SIZE as u32,
                    usb_audio::HAPTICS_CHANNEL as u32,
                ];
                if v[..4] != crate_says {
                    wrong += 1;
                    eprintln!("the sound card's stream: the shells {:?}, the crate {crate_says:?}", &v[..4]);
                }
                up = Some(Upsampler::new(v[4]));
            }
            "w" if audio => {
                *s.output_mut() = effects(held);
                let frames: Vec<[i16; 2]> = (0..FRAMES)
                    .map(|i| {
                        let at = |k: usize| {
                            if rest == "-" { 0 } else { u16::from_str_radix(&rest[4 * k..4 * k + 4], 16).unwrap() as i16 }
                        };
                        [at(2 * i), at(2 * i + 1)]
                    })
                    .collect();
                drain(&mut s, &mut want);
                let mut bytes = Vec::new();
                up.as_mut().expect("an l line first").push(&frames, |f| {
                    bytes.extend(f.iter().flat_map(|v| v.to_le_bytes()));
                });
                want.push(if bytes.is_empty() { "a -".into() } else { format!("a {}", hex(&bytes)) });
            }
            "a" => got.push(line.clone()),
            "w" => {
                *s.output_mut() = effects(held);
                let frames: Option<Vec<Frame>> = (rest != "-").then(|| {
                    (0..FRAMES)
                        .map(|i| {
                            let at = |k: usize| {
                                let v = u16::from_str_radix(&rest[4 * k..4 * k + 4], 16).unwrap();
                                v as i16 as f32 / 32768.0
                            };
                            [at(2 * i), at(2 * i + 1)]
                        })
                        .collect()
                });
                let gave = frames.is_some();
                if gave || s.wants_tick() {
                    if gave && voice.is_none() {
                        let feed = Arc::new(Mutex::new(Feed::default()));
                        feed.lock().unwrap().frames.extend(std::iter::repeat_n([0.0; 2], nacc));
                        s.haptics().play(FeedSource(feed.clone()));
                        voice = Some(feed);
                    }
                    if !gave {
                        if let Some(v) = &voice {
                            v.lock().unwrap().finish = true;
                        }
                    }
                    for i in 0..FRAMES {
                        if let Some(v) = &voice {
                            let f = frames.as_ref().map_or([0.0; 2], |f| f[i]);
                            v.lock().unwrap().frames.push_back(f);
                        }
                        nacc += 1;
                        if nacc == BLOCK {
                            nacc = 0;
                            s.tick();
                            drain(&mut s, &mut want);
                            if !gave {
                                voice = None; // the mixer let it go at this block's end
                            }
                        }
                    }
                } else {
                    nacc = 0;
                }
                drain(&mut s, &mut want);
            }
            "r" => got.push(rest.to_string()),
            "s" => {
                check(tick - 1, &mut want, &mut got, &mut wrong, &mut reports);
                // The game ends: the motors and the triggers stopped, the lights left.
                let o = s.output_mut();
                o.rumble = Rumble::default();
                o.left_trigger = TriggerEffect::Off.try_into().unwrap();
                o.right_trigger = TriggerEffect::Off.try_into().unwrap();
                drain(&mut s, &mut want);
                tick += 1;
            }
            _ => panic!("harness said {line:?}"),
        }
    }
    check(tick - 1, &mut want, &mut got, &mut wrong, &mut reports);
    let link = match &up {
        _ if bt => "Bluetooth".to_string(),
        Some(u) => format!("USB, its sound card at {} Hz", u.rate()),
        None => "USB".to_string(),
    };
    if wrong > 0 {
        eprintln!("{link}: {wrong} of {tick} ticks differ");
        std::process::exit(1);
    }
    let what = if audio { "reports and each tick's frames for the sound card" } else { "reports" };
    println!("{link}: {tick} ticks, {reports} {what}, every one the Rust crate's");
}

/// The crate's button for bit `n` of its bit set.
fn ds5_native_bit(n: u32) -> Buttons {
    const ALL: [Buttons; 23] = [
        Buttons::SQUARE,
        Buttons::CROSS,
        Buttons::CIRCLE,
        Buttons::TRIANGLE,
        Buttons::L1,
        Buttons::R1,
        Buttons::L2,
        Buttons::R2,
        Buttons::CREATE,
        Buttons::OPTIONS,
        Buttons::L3,
        Buttons::R3,
        Buttons::PS,
        Buttons::TOUCHPAD,
        Buttons::MUTE,
        Buttons::UP,
        Buttons::RIGHT,
        Buttons::DOWN,
        Buttons::LEFT,
        Buttons::EDGE_FN_LEFT,
        Buttons::EDGE_FN_RIGHT,
        Buttons::EDGE_PADDLE_LEFT,
        Buttons::EDGE_PADDLE_RIGHT,
    ];
    assert_eq!(ALL[n as usize].bits(), 1 << n, "the crate's bits are as ds5p.h has them");
    ALL[n as usize]
}
