use std::fs::{self, OpenOptions};
use std::io::{BufReader, Read, Write};
use std::path::{Path, PathBuf};
use std::process::{Child, Command, Stdio};

use anyhow::{anyhow, bail, Context, Result};
use avs_rs::{Avs, AvsFramebuffer, AvsPixelFormat};

use super::VideoArgs;

const SAMPLE_RATE: usize = 48_000;

pub fn validate(args: &VideoArgs) -> Result<()> {
    if let Some(input) = args.input.as_deref() {
        if !fs::metadata(input)
            .with_context(|| format!("Audio input {input:?}"))?
            .is_file()
        {
            bail!("Audio input must be a file");
        }
    } else if args.length.is_none() {
        bail!("Live video rendering requires --length");
    }
    if !args.framerate.is_finite() || !(1.0..=240.0).contains(&args.framerate) {
        bail!("Video framerate must be finite and between 1 and 240");
    }
    if let Some(length) = args.length {
        if !length.is_finite()
            || length <= 0.0
            || length * SAMPLE_RATE as f64 >= i64::MAX as f64
        {
            bail!("Video length must be finite, positive, and representable in sample time");
        }
    }
    if args.output.is_empty() || Path::new(&args.output).file_name().is_none() {
        bail!("Video output must name a file");
    }
    if Path::new(&args.output).exists() {
        bail!("Video output already exists: {:?}", args.output);
    }
    Ok(())
}

struct Process {
    child: Child,
    name: &'static str,
}

impl Process {
    fn spawn(command: &mut Command, name: &'static str) -> Result<Self> {
        Ok(Self {
            child: command
                .spawn()
                .with_context(|| format!("Starting {name}; ffmpeg must be on PATH"))?,
            name,
        })
    }

    fn finish(&mut self) -> Result<()> {
        let status =
            self.child.wait().with_context(|| format!("Waiting for {}", self.name))?;
        if !status.success() {
            bail!("{} failed: {status}", self.name);
        }
        Ok(())
    }
}

impl Drop for Process {
    fn drop(&mut self) {
        if !matches!(self.child.try_wait(), Ok(Some(_))) {
            let _ = self.child.kill();
            let _ = self.child.wait();
        }
    }
}

struct AudioDecoder {
    process: Process,
    reader: BufReader<std::process::ChildStdout>,
    bytes: Vec<u8>,
    left: Vec<f32>,
    right: Vec<f32>,
    eof: bool,
}

impl AudioDecoder {
    fn new(input: &str) -> Result<Self> {
        let mut process = Process::spawn(
            Command::new("ffmpeg")
                .args([
                    "-nostdin",
                    "-v",
                    "error",
                    "-i",
                    input,
                    "-map",
                    "0:a:0",
                    "-vn",
                    "-sn",
                    "-dn",
                    "-ac",
                    "2",
                    "-ar",
                    "48000",
                    "-f",
                    "f32le",
                    "-c:a",
                    "pcm_f32le",
                    "pipe:1",
                ])
                .stdin(Stdio::null())
                .stdout(Stdio::piped()),
            "ffmpeg audio decoder",
        )?;
        let output = process
            .child
            .stdout
            .take()
            .ok_or_else(|| anyhow!("Audio decoder has no output pipe"))?;
        Ok(Self {
            process,
            reader: BufReader::new(output),
            bytes: Vec::new(),
            left: Vec::new(),
            right: Vec::new(),
            eof: false,
        })
    }

    fn read(&mut self, count: usize) -> Result<usize> {
        self.bytes.resize(count * 8, 0);
        self.left.clear();
        self.right.clear();
        self.left.resize(count, 0.0);
        self.right.resize(count, 0.0);
        let mut filled = 0;
        while !self.eof && filled < self.bytes.len() {
            match self.reader.read(&mut self.bytes[filled..]) {
                Ok(0) => {
                    self.process.finish()?;
                    self.eof = true;
                }
                Ok(length) => filled += length,
                Err(error) if error.kind() == std::io::ErrorKind::Interrupted => {
                    continue
                }
                Err(error) => return Err(error).context("Reading decoded audio"),
            }
        }
        if filled % 8 != 0 {
            bail!("Audio decoder returned an incomplete stereo frame");
        }
        for (i, frame) in self.bytes[..filled].as_chunks::<8>().0.iter().enumerate() {
            let left = f32::from_le_bytes([frame[0], frame[1], frame[2], frame[3]]);
            let right = f32::from_le_bytes([frame[4], frame[5], frame[6], frame[7]]);
            self.left[i] = if left.is_finite() { left } else { 0.0 };
            self.right[i] = if right.is_finite() { right } else { 0.0 };
        }
        Ok(filled / 8)
    }

    fn feed(&self, avs: &Avs, start: i64) -> Result<()> {
        let mut end = start;
        for (left, right) in self.left.chunks(1024).zip(self.right.chunks(1024)) {
            end += left.len() as i64;
            avs.audio_set((left, right), SAMPLE_RATE, end)?;
        }
        Ok(())
    }
}

struct TemporaryOutput(PathBuf);

impl TemporaryOutput {
    fn new(output: &Path) -> Result<Self> {
        let parent = output
            .parent()
            .ok_or_else(|| anyhow!("Video output has no parent directory"))?;
        let extension =
            output.extension().and_then(|s| s.to_str()).map_or("mp4", |s| s);
        for attempt in 0..100 {
            let path = parent.join(format!(
                ".avs-video-{}-{attempt}.{extension}",
                std::process::id()
            ));
            match OpenOptions::new().write(true).create_new(true).open(&path) {
                Ok(_) => return Ok(Self(path)),
                Err(error) if error.kind() == std::io::ErrorKind::AlreadyExists => {
                    continue
                }
                Err(error) => {
                    return Err(error).context("Creating temporary video output")
                }
            }
        }
        bail!("Cannot reserve a temporary video output");
    }

    fn publish(self, output: &Path) -> Result<()> {
        fs::hard_link(&self.0, output).with_context(|| {
            format!("Publishing video to {output:?} without overwriting existing files")
        })?;
        Ok(())
    }
}

impl Drop for TemporaryOutput {
    fn drop(&mut self) {
        let _ = fs::remove_file(&self.0);
    }
}

fn video_encoder(
    args: &VideoArgs,
    input: Option<&str>,
    output: &Path,
    width: usize,
    height: usize,
) -> Result<Process> {
    let mut command = Command::new("ffmpeg");
    command
        .args([
            "-nostdin",
            "-v",
            "error",
            "-y",
            "-f",
            "rawvideo",
            "-pixel_format",
            "bgr0",
            "-video_size",
        ])
        .arg(format!("{width}x{height}"))
        .arg("-framerate")
        .arg(args.framerate.to_string())
        .args(["-i", "pipe:0"]);
    if let Some(input) = input {
        command.args([
            "-i",
            input,
            "-map",
            "0:v:0",
            "-map",
            "1:a:0",
            "-c:a",
            "aac",
            "-b:a",
            "192k",
            "-af",
            "apad",
            "-shortest",
        ]);
    } else {
        command.args(["-map", "0:v:0", "-an"]);
    }
    command.args([
        "-c:v", "libx264", "-preset", "fast", "-crf", "18", "-pix_fmt", "yuv420p",
        "-threads", "15",
    ]);
    command.arg(output).stdin(Stdio::piped()).stdout(Stdio::null());
    Process::spawn(&mut command, "ffmpeg video encoder")
}

fn timestamp(frame: u64, scale: usize, framerate: f64) -> Result<i64> {
    let value = frame as f64 * scale as f64 / framerate;
    if !value.is_finite() || value >= i64::MAX as f64 {
        bail!("Video timestamp exceeds the renderer's time range");
    }
    Ok(value.floor() as i64)
}

pub fn render(avs: Avs, width: usize, height: usize, args: VideoArgs) -> Result<()> {
    validate(&args)?;
    let input = args.input.as_deref();
    let mut audio = input.map(AudioDecoder::new).transpose()?;
    let temporary = TemporaryOutput::new(Path::new(&args.output))?;
    let mut encoder = video_encoder(&args, input, &temporary.0, width, height)?;
    let count = width
        .checked_mul(height)
        .ok_or_else(|| anyhow!("Framebuffer dimensions overflow"))?;
    let mut pixels = vec![0; count];
    let mut framebuffer = AvsFramebuffer::new(&mut pixels, width, height)?;
    let mut bytes = vec![
        0;
        count.checked_mul(4).ok_or_else(|| anyhow!(
            "Framebuffer byte size overflows"
        ))?
    ];
    let mut frame = 0u64;
    let started = std::time::Instant::now();
    loop {
        if args.length.is_some_and(|length| frame as f64 / args.framerate >= length) {
            break;
        }
        let start = timestamp(frame, SAMPLE_RATE, args.framerate)?;
        let end = timestamp(frame + 1, SAMPLE_RATE, args.framerate)?;
        let time = if let Some(audio) = audio.as_mut() {
            let decoded = audio.read(usize::try_from(end - start)?)?;
            if decoded == 0 && audio.eof {
                if frame == 0 {
                    bail!("Input contains no decoded audio samples");
                }
                if args.length.is_none() {
                    break;
                }
            }
            timestamp(frame, 1000, args.framerate)?
        } else {
            let deadline =
                std::time::Duration::try_from_secs_f64(frame as f64 / args.framerate)?;
            std::thread::sleep(deadline.saturating_sub(started.elapsed()));
            -1
        };
        // Look ahead for EOF, but do not feed future samples into the render window.
        avs.render_frame(&mut framebuffer, time, false, AvsPixelFormat::Rgb0_8)?;
        for (pixel, bytes) in
            framebuffer.pixels().iter().zip(bytes.as_chunks_mut::<4>().0)
        {
            bytes.copy_from_slice(&pixel.to_le_bytes());
        }
        encoder
            .child
            .stdin
            .as_mut()
            .ok_or_else(|| anyhow!("Video encoder has no input pipe"))?
            .write_all(&bytes)
            .with_context(|| format!("Writing video frame {frame}"))?;
        if let Some(audio) = audio.as_ref() {
            audio.feed(&avs, start)?;
        }
        frame += 1;
    }
    drop(encoder.child.stdin.take());
    encoder.finish()?;
    temporary.publish(Path::new(&args.output))?;
    eprintln!("Rendered {frame} frames to {}", args.output);
    Ok(())
}
