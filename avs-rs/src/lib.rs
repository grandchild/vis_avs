#![allow(non_upper_case_globals)]
#![allow(non_camel_case_types)]
#![allow(non_snake_case)]

include!("../bindings/bindings.rs");

use std::collections::BTreeMap;
use std::error::Error;
use std::ffi::{CStr, CString};
use std::fmt;
use std::path::Path;
use std::rc::Rc;
use std::slice;

mod api_lock;
mod c_enum;
use avs_binding_macros::FromCEnum;
use c_enum::FromCEnum;

mod editor;
pub use editor::*;

#[derive(Debug, Default, FromCEnum, PartialEq)]
#[repr(u32)]
pub enum AvsPixelFormat {
    #[default]
    Rgb0_8 = AVS_PIXEL_RGB0_8,
}

#[derive(Debug, Default, FromCEnum, PartialEq)]
#[repr(u32)]
pub enum AvsAudioSource {
    #[default]
    Internal = AVS_AUDIO_INTERNAL,
    External = AVS_AUDIO_EXTERNAL,
}

#[derive(Debug, Default, FromCEnum, PartialEq)]
#[repr(u32)]
pub enum AvsBeatSource {
    #[default]
    Internal = AVS_BEAT_INTERNAL,
    External = AVS_BEAT_EXTERNAL,
}

#[derive(Debug, Default, FromCEnum, PartialEq)]
#[repr(u32)]
pub enum AvsLogLevel {
    None = AVS_LOG_NONE,
    Error = AVS_LOG_ERR,
    #[default]
    Warn = AVS_LOG_WARN,
    Info = AVS_LOG_INFO,
    Debug = AVS_LOG_DEBUG,
}

#[derive(Debug)]
struct AvsInstance {
    handle: AVS_Handle,
}

#[avs_binding_macros::serialize_ffi]
impl Drop for AvsInstance {
    fn drop(&mut self) {
        unsafe { avs_free(self.handle) }
    }
}

#[derive(Debug)]
pub struct Avs {
    instance: Rc<AvsInstance>,
    effect_library: BTreeMap<AVS_Effect_Handle, AvsEffect>,
}

#[avs_binding_macros::serialize_ffi]
impl Avs {
    pub fn new(
        base_path: Option<&str>,
        audio_source: AvsAudioSource,
        beat_source: AvsBeatSource,
        log_file_path: Option<&str>,
    ) -> Result<Self, AvsError> {
        let base_path = base_path
            .map(CString::new)
            .transpose()
            .map_err(|_| AvsError::with_str("init: null byte in base path"))?;
        let log_file_path = log_file_path
            .map(CString::new)
            .transpose()
            .map_err(|_| AvsError::with_str("init: null byte in log file path"))?;
        let handle = unsafe {
            avs_init(
                base_path.as_ref().map_or(std::ptr::null(), |s| s.as_ptr()),
                audio_source.to_value(),
                beat_source.to_value(),
                log_file_path.as_ref().map_or(std::ptr::null(), |s| s.as_ptr()),
            )
        };
        if handle == 0 {
            return Err(AvsError::last(0, "init"));
        }
        let instance = Rc::new(AvsInstance { handle });
        let effect_library = Self::load_effect_library(handle)?;
        Ok(Self { instance, effect_library })
    }

    pub fn render_frame(
        &self,
        framebuffer: &mut AvsFramebuffer,
        time_in_ms: i64,
        is_beat: bool,
        pixel_format: AvsPixelFormat,
    ) -> Result<(), AvsError> {
        self.check(
            unsafe {
                avs_render_frame(
                    self.instance.handle,
                    framebuffer.pixels.as_mut_ptr().cast(),
                    framebuffer.width,
                    framebuffer.height,
                    time_in_ms,
                    is_beat,
                    pixel_format.to_value(),
                )
            },
            "render_frame",
        )
    }

    pub fn audio_set(
        &self,
        audio_data: (&[f32], &[f32]),
        samples_per_second: usize,
        end_time_in_samples: i64,
    ) -> Result<i32, AvsError> {
        if audio_data.0.len() != audio_data.1.len() {
            return Err(AvsError::with_str(
                "audio_set: channels must have the same length",
            ));
        }
        let available = unsafe {
            avs_audio_set(
                self.instance.handle,
                audio_data.0.as_ptr(),
                audio_data.1.as_ptr(),
                audio_data.0.len(),
                samples_per_second,
                end_time_in_samples,
            )
        };
        match available {
            -1 => Err(self.error("audio_set")),
            _ => Ok(available),
        }
    }

    pub fn audio_device_count(&self) -> Result<usize, AvsError> {
        usize::try_from(unsafe { avs_audio_device_count(self.instance.handle) })
            .map_err(|_| self.error("audio_device_count"))
    }

    pub fn audio_devices(&self) -> Result<Vec<String>, AvsError> {
        let count = self.audio_device_count()?;
        if count == 0 {
            return Ok(Vec::new());
        }
        let names = unsafe { avs_audio_device_names(self.instance.handle) };
        let names = unsafe { borrowed_slice(names, count) }?;
        names
            .iter()
            .map(|&name| {
                str_from_c_lossy(name).ok_or_else(|| {
                    AvsError::with_str("audio_devices: null device name")
                })
            })
            .collect()
    }

    pub fn audio_device_set(&self, device: &str) -> Result<(), AvsError> {
        let index =
            self.audio_devices()?.iter().position(|name| name == device).ok_or_else(
                || {
                    AvsError::with_string(format!(
                        "audio_device_set: device {device:?} not found"
                    ))
                },
            )?;
        self.audio_device_set_index(
            i32::try_from(index)
                .map_err(|_| AvsError::with_str("audio_device_set: index overflow"))?,
        )
    }

    pub fn audio_device_set_index(&self, index: i32) -> Result<(), AvsError> {
        self.check(
            unsafe { avs_audio_device_set(self.instance.handle, index) },
            "audio_device_set",
        )
    }

    pub fn input_key_set(&self, key: u32, state: bool) -> Result<(), AvsError> {
        self.check(
            unsafe { avs_input_key_set(self.instance.handle, key, state) },
            "input_key_set",
        )
    }

    pub fn input_mouse_pos_set(&self, x: f64, y: f64) -> Result<(), AvsError> {
        self.check(
            unsafe { avs_input_mouse_pos_set(self.instance.handle, x, y) },
            "input_mouse_pos_set",
        )
    }

    pub fn input_mouse_button_set(
        &self,
        button: u32,
        state: bool,
    ) -> Result<(), AvsError> {
        self.check(
            unsafe { avs_input_mouse_button_set(self.instance.handle, button, state) },
            "input_mouse_button_set",
        )
    }

    pub fn preset_load(&mut self, file_path: &Path) -> Result<(), AvsError> {
        let path = path_cstring(file_path)?;
        self.check(
            unsafe { avs_preset_load(self.instance.handle, path.as_ptr()) },
            "preset_load",
        )
    }

    pub fn preset_set(&mut self, preset: &str) -> Result<(), AvsError> {
        let preset = CString::new(preset)
            .map_err(|_| AvsError::with_str("preset_set: null byte in JSON"))?;
        self.check(
            unsafe { avs_preset_set(self.instance.handle, preset.as_ptr()) },
            "preset_set",
        )
    }

    pub fn preset_save(
        &self,
        file_path: &Path,
        as_remix: bool,
        indent: bool,
    ) -> Result<(), AvsError> {
        let path = path_cstring(file_path)?;
        self.check(
            unsafe {
                avs_preset_save(self.instance.handle, path.as_ptr(), as_remix, indent)
            },
            "preset_save",
        )
    }

    pub fn preset_get(&self, as_remix: bool, indent: bool) -> Result<String, AvsError> {
        str_from_c_lossy(unsafe {
            avs_preset_get(self.instance.handle, as_remix, indent)
        })
        .ok_or_else(|| self.error("preset_get"))
    }

    pub fn preset_set_legacy(&mut self, preset: &[u8]) -> Result<(), AvsError> {
        self.check(
            unsafe {
                avs_preset_set_legacy(
                    self.instance.handle,
                    preset.as_ptr(),
                    preset.len(),
                )
            },
            "preset_set_legacy",
        )
    }

    pub fn preset_get_legacy(&self) -> Result<Vec<u8>, AvsError> {
        let mut length = 0;
        let data = unsafe { avs_preset_get_legacy(self.instance.handle, &mut length) };
        if data.is_null() {
            return Err(self.error("preset_get_legacy"));
        }
        Ok(unsafe { borrowed_slice(data, length) }?.to_vec())
    }

    pub fn preset_save_legacy(&self, file_path: &Path) -> Result<(), AvsError> {
        let path = path_cstring(file_path)?;
        self.check(
            unsafe { avs_preset_save_legacy(self.instance.handle, path.as_ptr()) },
            "preset_save_legacy",
        )
    }

    pub fn preset_format_schema() -> Result<String, AvsError> {
        str_from_c_lossy(unsafe { avs_preset_format_schema() })
            .ok_or_else(|| AvsError::last(0, "preset_format_schema"))
    }

    pub fn lib_version() -> AVS_Version {
        unsafe { *avs_version() }
    }

    pub fn set_log_level(level: AvsLogLevel) {
        unsafe { avs_set_log_level(level.to_value()) }
    }

    fn error(&self, operation: &str) -> AvsError {
        AvsError::last(self.instance.handle, operation)
    }

    fn check(&self, success: bool, operation: &str) -> Result<(), AvsError> {
        if success {
            Ok(())
        } else {
            Err(self.error(operation))
        }
    }
}

pub struct AvsFramebuffer<'a> {
    pixels: &'a mut [u32],
    width: usize,
    height: usize,
}

impl<'a> AvsFramebuffer<'a> {
    fn pixel_count(width: usize, height: usize) -> Result<usize, AvsError> {
        if width == 0 || height == 0 || width % 4 != 0 || height % 2 != 0 {
            return Err(AvsError::with_str(
                "framebuffer: width must be positive and divisible by 4; height by 2",
            ));
        }
        width
            .checked_mul(height)
            .filter(|&count| count <= i32::MAX as usize / size_of::<u32>())
            .ok_or_else(|| AvsError::with_str("framebuffer: dimensions are too large"))
    }

    pub fn new(
        pixels: &'a mut [u32],
        width: usize,
        height: usize,
    ) -> Result<Self, AvsError> {
        let count = Self::pixel_count(width, height)?;
        let pixels = pixels.get_mut(..count).ok_or_else(|| {
            AvsError::with_str("framebuffer: pixel buffer is too small")
        })?;
        Ok(Self { pixels, width, height })
    }

    pub fn from_bytes(
        bytes: &'a mut [u8],
        width: usize,
        height: usize,
    ) -> Result<Self, AvsError> {
        let count = Self::pixel_count(width, height)?;
        let bytes = bytes.get_mut(..count * size_of::<u32>()).ok_or_else(|| {
            AvsError::with_str("framebuffer: byte buffer is too small")
        })?;
        // Every bit pattern is a valid u32; the aligned middle stays exclusively borrowed.
        let (prefix, pixels, suffix) = unsafe { bytes.align_to_mut::<u32>() };
        if !prefix.is_empty() || !suffix.is_empty() {
            return Err(AvsError::with_str(
                "framebuffer: byte buffer is not aligned for 32-bit pixels",
            ));
        }
        Ok(Self { pixels, width, height })
    }

    pub fn pixels(&self) -> &[u32] {
        self.pixels
    }
    pub fn pixels_mut(&mut self) -> &mut [u32] {
        self.pixels
    }
    pub fn width(&self) -> usize {
        self.width
    }
    pub fn height(&self) -> usize {
        self.height
    }
}

#[derive(Debug)]
pub struct AvsError {
    pub message: String,
}

#[avs_binding_macros::serialize_ffi]
impl AvsError {
    pub fn with_string(message: String) -> Self {
        Self { message }
    }
    pub fn with_str(message: &str) -> Self {
        Self::with_string(message.to_owned())
    }

    fn last(handle: AVS_Handle, operation: &str) -> Self {
        let message = str_from_c_lossy_or_empty(unsafe { avs_error_str(handle) });
        Self::with_string(format!(
            "{operation}: {}",
            if message.is_empty() { "operation failed" } else { &message }
        ))
    }

    fn check_last(handle: AVS_Handle, operation: &str) -> Result<(), Self> {
        let message = str_from_c_lossy_or_empty(unsafe { avs_error_str(handle) });
        if message.is_empty() {
            Ok(())
        } else {
            Err(Self::with_string(format!("{operation}: {message}")))
        }
    }
}

impl fmt::Display for AvsError {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        f.write_str(&self.message)
    }
}
impl Error for AvsError {}

fn path_cstring(path: &Path) -> Result<CString, AvsError> {
    CString::new(
        path.to_str().ok_or_else(|| AvsError::with_str("path has invalid encoding"))?,
    )
    .map_err(|_| AvsError::with_str("null byte in path"))
}

unsafe fn borrowed_slice<'a, T>(
    data: *const T,
    length: usize,
) -> Result<&'a [T], AvsError> {
    if length == 0 {
        return Ok(&[]);
    }
    if data.is_null() || length > isize::MAX as usize / size_of::<T>() {
        return Err(AvsError::with_str("invalid array returned by AVS"));
    }
    Ok(unsafe { slice::from_raw_parts(data, length) })
}

fn str_from_c_lossy_or_empty(cstr: *const std::ffi::c_char) -> String {
    str_from_c_lossy(cstr).unwrap_or_default()
}

fn str_from_c_lossy(cstr: *const std::ffi::c_char) -> Option<String> {
    if cstr.is_null() {
        None
    } else {
        Some(unsafe { CStr::from_ptr(cstr) }.to_string_lossy().into_owned())
    }
}
