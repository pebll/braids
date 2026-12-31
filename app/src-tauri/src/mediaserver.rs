// mediaserver.rs
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

//! Videos and audio for the web view over HTTP on 127.0.0.1 (#55).
//!
//! WebKitGTK does not play media from the app's asset protocol, and from blob
//! URLs it feeds the decoder corrupted data (wrong offsets: "Invalid NAL unit
//! size", flicker, broken sound, then a decode error). Over HTTP with range
//! requests, its usual path, the same files play cleanly, and a video is no
//! longer read into memory first.
//!
//! Only this app can use it: a random token in every URL, local connections
//! only, and only files under braids' own data directories.

use std::fs::File;
use std::io::{BufRead, BufReader, Read, Seek, SeekFrom, Write};
use std::net::{TcpListener, TcpStream};
use std::path::{Path, PathBuf};
use std::sync::OnceLock;
use std::thread;
use std::time::Duration;

static BASE: OnceLock<Option<String>> = OnceLock::new();

/// "http://127.0.0.1:<port>/<token>" (None if the server could not start);
/// a file is `<base>/m?p=<percent-encoded path>`.
pub fn base() -> Option<String> {
    BASE.get_or_init(start).clone()
}

fn start() -> Option<String> {
    let listener = TcpListener::bind("127.0.0.1:0").ok()?;
    let port = listener.local_addr().ok()?.port();
    let token = random_token()?;
    let expected = format!("/{token}/");
    thread::spawn(move || {
        for stream in listener.incoming().flatten() {
            let expected = expected.clone();
            thread::spawn(move || {
                let _ = serve(stream, &expected);
            });
        }
    });
    Some(format!("http://127.0.0.1:{port}/{token}"))
}

fn random_token() -> Option<String> {
    let mut bytes = [0u8; 16];
    File::open("/dev/urandom").ok()?.read_exact(&mut bytes).ok()?;
    Some(bytes.iter().map(|b| format!("{b:02x}")).collect())
}

fn allowed_roots() -> Vec<PathBuf> {
    // Only serve files from braids' own data directories, not the entire
    // home directory or world-readable /tmp.
    let mut roots = Vec::new();
    if let Some(home) = std::env::var_os("HOME").filter(|h| !h.is_empty()) {
        let home = PathBuf::from(home);
        roots.push(home.join(".config/braids"));
        roots.push(home.join(".local/share/braids"));
    }
    if let Some(config) = std::env::var_os("XDG_CONFIG_HOME").filter(|h| !h.is_empty()) {
        roots.push(PathBuf::from(config).join("braids"));
    }
    if let Some(data) = std::env::var_os("XDG_DATA_HOME").filter(|h| !h.is_empty()) {
        roots.push(PathBuf::from(data).join("braids"));
    }
    roots.into_iter().filter_map(|r| r.canonicalize().ok()).collect()
}

/// The file a request may read: an existing regular file under the roots.
fn resolve(path: &str) -> Option<PathBuf> {
    let file = Path::new(path).canonicalize().ok()?;
    let ok = file.is_file() && allowed_roots().iter().any(|root| file.starts_with(root));
    ok.then_some(file)
}

fn mime(path: &Path) -> &'static str {
    let ext = path.extension().and_then(|e| e.to_str()).unwrap_or("").to_ascii_lowercase();
    match ext.as_str() {
        "mp4" | "m4v" => "video/mp4",
        "mov" => "video/quicktime",
        "webm" => "video/webm",
        "mkv" => "video/x-matroska",
        "3gp" => "video/3gpp",
        "ogv" => "video/ogg",
        "mp3" => "audio/mpeg",
        "m4a" => "audio/mp4",
        "aac" => "audio/aac",
        "wav" => "audio/wav",
        "flac" => "audio/flac",
        "ogg" | "oga" | "opus" => "audio/ogg",
        "weba" => "audio/webm",
        _ => "application/octet-stream",
    }
}

/// "bytes=a-b", "bytes=a-", "bytes=-n" for a file of `size` bytes:
/// Some((first, last)), None for a range that cannot be served
fn parse_range(value: &str, size: u64) -> Option<(u64, u64)> {
    let spec = value.trim().strip_prefix("bytes=")?.split(',').next()?.trim();
    let (a, b) = spec.split_once('-')?;
    let (first, last) = if a.is_empty() {
        let n: u64 = b.parse().ok()?;
        (size.saturating_sub(n), size.checked_sub(1)?)
    } else {
        let first: u64 = a.parse().ok()?;
        let last = if b.is_empty() { size.checked_sub(1)? } else { b.parse::<u64>().ok()?.min(size.checked_sub(1)?) };
        (first, last)
    };
    (first <= last && last < size).then_some((first, last))
}

fn serve(stream: TcpStream, expected_prefix: &str) -> std::io::Result<()> {
    stream.set_read_timeout(Some(Duration::from_secs(15)))?;
    let mut reader = BufReader::new(stream.try_clone()?);
    let mut out = stream;

    let mut request_line = String::new();
    reader.read_line(&mut request_line)?;
    let mut range = None;
    let mut header_bytes = 0;
    loop {
        let mut line = String::new();
        let n = reader.read_line(&mut line)?;
        header_bytes += n;
        if n == 0 || line == "\r\n" || line == "\n" || header_bytes > 16 * 1024 {
            break;
        }
        if let Some((name, value)) = line.split_once(':') {
            if name.trim().eq_ignore_ascii_case("range") {
                range = Some(value.trim().to_string());
            }
        }
    }

    let mut parts = request_line.split_whitespace();
    let method = parts.next().unwrap_or("");
    let target = parts.next().unwrap_or("");
    let head = method == "HEAD";
    if method != "GET" && !head {
        return respond(&mut out, "405 Method Not Allowed", &[]);
    }

    // /<token>/m?p=<path>
    let Some(rest) = target.strip_prefix(expected_prefix) else {
        return respond(&mut out, "404 Not Found", &[]);
    };
    let query = rest.split_once('?').map(|(_, q)| q).unwrap_or("");
    let path = url::form_urlencoded::parse(query.as_bytes()).find(|(k, _)| k == "p").map(|(_, v)| v.into_owned());
    let Some(file_path) = path.as_deref().and_then(resolve) else {
        return respond(&mut out, "404 Not Found", &[]);
    };

    let mut file = File::open(&file_path)?;
    let size = file.metadata()?.len();
    let content_type = mime(&file_path);
    let (status, first, last) = match range.as_deref() {
        Some(r) => match parse_range(r, size) {
            Some((first, last)) => ("206 Partial Content", first, last),
            None => {
                let cr = format!("bytes */{size}");
                return respond(&mut out, "416 Range Not Satisfiable", &[("Content-Range", &cr)]);
            }
        },
        None => ("200 OK", 0, size.saturating_sub(1)),
    };
    let length = if size == 0 { 0 } else { last - first + 1 };

    let content_range = format!("bytes {first}-{last}/{size}");
    let length_text = length.to_string();
    let mut headers = vec![("Content-Type", content_type), ("Accept-Ranges", "bytes"), ("Content-Length", length_text.as_str())];
    if status.starts_with("206") {
        headers.push(("Content-Range", content_range.as_str()));
    }
    write_head(&mut out, status, &headers)?;
    if head || length == 0 {
        return out.flush();
    }

    file.seek(SeekFrom::Start(first))?;
    let mut left = length;
    let mut buf = vec![0u8; 256 * 1024];
    while left > 0 {
        let want = buf.len().min(left as usize);
        let n = file.read(&mut buf[..want])?;
        if n == 0 {
            break;
        }
        out.write_all(&buf[..n])?;
        left -= n as u64;
    }
    out.flush()
}

fn write_head(out: &mut TcpStream, status: &str, headers: &[(&str, &str)]) -> std::io::Result<()> {
    let mut head = format!("HTTP/1.1 {status}\r\nConnection: close\r\nCache-Control: no-store\r\n");
    for (name, value) in headers {
        head.push_str(&format!("{name}: {value}\r\n"));
    }
    head.push_str("\r\n");
    out.write_all(head.as_bytes())
}

fn respond(out: &mut TcpStream, status: &str, headers: &[(&str, &str)]) -> std::io::Result<()> {
    let mut all = headers.to_vec();
    all.push(("Content-Length", "0"));
    write_head(out, status, &all)?;
    out.flush()
}

#[cfg(test)]
mod tests {
    use super::parse_range;

    #[test]
    fn ranges() {
        assert_eq!(parse_range("bytes=0-99", 1000), Some((0, 99)));
        assert_eq!(parse_range("bytes=900-", 1000), Some((900, 999)));
        assert_eq!(parse_range("bytes=-100", 1000), Some((900, 999)));
        assert_eq!(parse_range("bytes=0-5000", 1000), Some((0, 999)));
        assert_eq!(parse_range("bytes=1000-", 1000), None);
        assert_eq!(parse_range("bytes=5-1", 1000), None);
        assert_eq!(parse_range("items=0-1", 1000), None);
    }
}
