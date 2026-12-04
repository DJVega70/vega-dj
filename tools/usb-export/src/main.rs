//! VegaUsbExport - helper for Vega Productions DJ.
//!
//!   VegaUsbExport export <manifest.json>   write PIONEER/rekordbox/export.pdb for the tracks + playlists in the manifest
//!   VegaUsbExport verify <usb root>        read the export back (database + every ANLZ file) and print a JSON report
//!   VegaUsbExport anlz-folder <path>       the USBANLZ folder players expect for a device path (P016/0000875E)
//!
//! Vega writes the audio files and the ANLZ analysis files itself; this helper owns the database, which rekordcrate
//! (MPL-2.0, by Jan Holthuis and contributors) writes in the layout rekordbox uses.

use binrw::BinRead;
use rekordcrate::anlz::{Content, ANLZ};
use rekordcrate::device::layout::anlz_folder;
use rekordcrate::device::PlaylistNode;
use rekordcrate::util::{ColorIndex, FileType, Rating};
use rekordcrate::{DeviceExport, PlaylistTreeNodeId, Track};
use serde::Deserialize;
use std::collections::HashMap;
use std::path::Path;

#[derive(Deserialize)]
struct Manifest {
    root: String,
    /// "fresh": start a new database (the stick only holds Vega exports). "append": add to an existing rekordbox export.
    mode: String,
    tracks: Vec<MTrack>,
    playlists: Vec<MPlaylist>,
}

#[derive(Deserialize, Default)]
#[serde(default)]
struct MTrack {
    title: String,
    artist: String,
    album: String,
    genre: String,
    key: String,
    comment: String,
    file_path: String,
    tempo: f32,
    duration: u32,
    sample_rate: u32,
    sample_depth: u16,
    bitrate: u32,
    file_size: u64,
    file_type: String,
    rating: u8,
    color: u8,
    date_added: String,
}

#[derive(Deserialize)]
struct MPlaylist {
    /// folder path, e.g. ["Vega", "Gigs"]
    #[serde(default)]
    folders: Vec<String>,
    name: String,
    tracks: Vec<usize>,
}

fn file_type(s: &str) -> FileType {
    match s.to_ascii_lowercase().as_str() {
        "mp3" => FileType::Mp3,
        "m4a" | "aac" | "mp4" | "alac" => FileType::M4a,
        "flac" => FileType::Flac,
        "wav" => FileType::Wav,
        "aif" | "aiff" => FileType::Aiff,
        _ => FileType::Unknown,
    }
}

fn rating(r: u8) -> Rating {
    match r { 1 => Rating::One, 2 => Rating::Two, 3 => Rating::Three, 4 => Rating::Four, 5 => Rating::Five, _ => Rating::Zero }
}

fn color(c: u8) -> ColorIndex {
    // rekordbox order: 1 pink, 2 red, 3 orange, 4 yellow, 5 green, 6 aqua, 7 blue, 8 purple
    match c {
        1 => ColorIndex::Pink, 2 => ColorIndex::Red, 3 => ColorIndex::Orange, 4 => ColorIndex::Yellow,
        5 => ColorIndex::Green, 6 => ColorIndex::Aqua, 7 => ColorIndex::Blue, 8 => ColorIndex::Purple,
        _ => ColorIndex::None,
    }
}

fn export(manifest_path: &str) -> Result<serde_json::Value, String> {
    let text = std::fs::read_to_string(manifest_path).map_err(|e| format!("manifest: {e}"))?;
    let m: Manifest = serde_json::from_str(&text).map_err(|e| format!("manifest: {e}"))?;
    let root = Path::new(&m.root);
    let pdb = root.join("PIONEER").join("rekordbox").join("export.pdb");
    let mut ex = if m.mode == "append" && pdb.exists() {
        DeviceExport::open(root).map_err(|e| format!("open existing export: {e}"))?
    } else {
        if pdb.exists() { let _ = std::fs::remove_file(&pdb); }
        let ext = root.join("PIONEER").join("rekordbox").join("exportExt.pdb");
        if ext.exists() { let _ = std::fs::remove_file(&ext); }
        DeviceExport::create(root).map_err(|e| format!("create export: {e}"))?
    };

    let mut ids = Vec::with_capacity(m.tracks.len());
    let mut folders = Vec::with_capacity(m.tracks.len());
    for t in &m.tracks {
        let filename = t.file_path.rsplit('/').next().unwrap_or("").to_string();
        let track = Track {
            title: t.title.clone(),
            artist: t.artist.clone(),
            album: t.album.clone(),
            genre: t.genre.clone(),
            key: t.key.clone(),
            comment: t.comment.clone(),
            file_path: t.file_path.clone(),
            filename,
            date_added: t.date_added.clone(),
            tempo: t.tempo,
            bitrate: t.bitrate,
            sample_rate: t.sample_rate,
            sample_depth: if t.sample_depth == 0 { 16 } else { t.sample_depth },
            duration_secs: t.duration.min(u16::MAX as u32) as u16,
            file_size: t.file_size.min(u32::MAX as u64) as u32,
            rating: rating(t.rating),
            color: color(t.color),
            file_type: file_type(&t.file_type),
            autoload_hotcues: true,
            ..Track::default()
        };
        let out = ex.add_track(&track).map_err(|e| format!("track '{}': {e}", t.title))?;
        ids.push(out.id);
        folders.push(anlz_folder(&t.file_path));
    }

    // playlists, under their folders (folders are created once and reused)
    let mut existing: HashMap<String, bool> = HashMap::new();
    if let Ok(nodes) = ex.playlists() {
        fn walk(n: &[PlaylistNode], out: &mut HashMap<String, bool>) {
            for x in n {
                match x {
                    PlaylistNode::Folder(f) => walk(&f.children, out),
                    PlaylistNode::Playlist(p) => { out.insert(p.name.clone(), true); }
                }
            }
        }
        walk(&nodes, &mut existing);
    }
    let mut folder_ids: HashMap<Vec<String>, PlaylistTreeNodeId> = HashMap::new();
    // reuse folders that are already on the stick (e.g. "VEGA DJ" from an earlier export)
    if let Ok(nodes) = ex.playlists() {
        fn walk(n: &[PlaylistNode], path: &mut Vec<String>, out: &mut HashMap<Vec<String>, PlaylistTreeNodeId>) {
            for x in n {
                if let PlaylistNode::Folder(f) = x {
                    path.push(f.name.clone());
                    out.insert(path.clone(), f.id);
                    walk(&f.children, path, out);
                    path.pop();
                }
            }
        }
        walk(&nodes, &mut vec![], &mut folder_ids);
    }
    let mut made = 0;
    for p in &m.playlists {
        let mut parent = PlaylistTreeNodeId::root();
        for depth in 0..p.folders.len() {
            let key = p.folders[..=depth].to_vec();
            parent = match folder_ids.get(&key) {
                Some(id) => *id,
                None => {
                    let id = ex.create_playlist_folder(&p.folders[depth], parent).map_err(|e| format!("folder: {e}"))?;
                    folder_ids.insert(key, id);
                    id
                }
            };
        }
        let mut name = p.name.clone();
        if m.mode == "append" && existing.contains_key(&name) { name.push_str(" (Vega)"); }
        let pl = ex.create_playlist(&name, parent).map_err(|e| format!("playlist '{}': {e}", p.name))?;
        for &i in &p.tracks {
            if let Some(id) = ids.get(i) { ex.add_track_to_playlist(pl, *id).map_err(|e| format!("playlist entry: {e}"))?; }
        }
        made += 1;
    }
    ex.save().map_err(|e| format!("save: {e}"))?;
    Ok(serde_json::json!({ "ok": true, "tracks": ids.len(), "playlists": made, "anlz": folders }))
}

fn verify(root: &str) -> Result<serde_json::Value, String> {
    let mut ex = DeviceExport::open(root).map_err(|e| format!("open: {e}"))?;
    let tracks = ex.tracks().map_err(|e| format!("tracks: {e}"))?;
    let playlists = ex.playlists().map_err(|e| format!("playlists: {e}"))?;
    let mut list = vec![];
    let mut errors = vec![];
    for (id, t) in &tracks {
        let base = Path::new(root).join("PIONEER").join("USBANLZ").join(anlz_folder(&t.file_path));
        let mut info = serde_json::json!({ "id": id.0, "title": t.title, "artist": t.artist, "tempo": t.tempo, "key": t.key,
                                           "path": t.file_path, "audio": Path::new(root).join(t.file_path.trim_start_matches('/')).exists() });
        for ext in ["DAT", "EXT"] {
            let f = base.join(format!("ANLZ0000.{ext}"));
            match std::fs::read(&f) {
                Err(e) => errors.push(format!("{}: {ext} missing ({e})", t.title)),
                Ok(bytes) => match ANLZ::read_be(&mut std::io::Cursor::new(&bytes)) {
                    Err(e) => errors.push(format!("{}: {ext} unreadable ({e})", t.title)),
                    Ok(a) => {
                        let mut kinds = vec![];
                        for s in &a.sections {
                            match &s.content {
                                Content::BeatGrid(g) => {
                                    info[format!("{ext}_beats")] = serde_json::json!(g.beats.len());
                                    if let Some(b) = g.beats.first() { info["first_beat_ms"] = serde_json::json!(b.time); info["first_beat_number"] = serde_json::json!(b.beat_number); }
                                    kinds.push("PQTZ");
                                }
                                Content::CueList(c) => { info[format!("{ext}_cues_{:?}", c.list_type)] = serde_json::json!(c.cues.len()); kinds.push("PCOB"); }
                                Content::ExtendedCueList(c) => {
                                    info[format!("{ext}_xcues_{:?}", c.list_type)] = serde_json::json!(c.cues.iter().map(|q| (q.hot_cue, q.time)).collect::<Vec<_>>());
                                    kinds.push("PCO2");
                                }
                                Content::Path(p) => {
                                    if p.path.to_string() != t.file_path { errors.push(format!("{}: {ext} path {} != {}", t.title, p.path, t.file_path)); }
                                    kinds.push("PPTH");
                                }
                                Content::WaveformPreview(w) => { info["preview_columns"] = serde_json::json!(w.data.len()); kinds.push("PWAV"); }
                                Content::TinyWaveformPreview(_) => kinds.push("PWV2"),
                                Content::WaveformDetail(w) => { info["detail_columns"] = serde_json::json!(w.data.len()); kinds.push("PWV3"); }
                                Content::WaveformColorDetail(w) => { info["color_detail_columns"] = serde_json::json!(w.data.len()); kinds.push("PWV5"); }
                                Content::WaveformColorPreview(_) => kinds.push("PWV4"),
                                Content::VBR(_) => kinds.push("PVBR"),
                                _ => kinds.push("other"),
                            }
                        }
                        info[format!("{ext}_sections")] = serde_json::json!(kinds);
                    }
                },
            }
        }
        list.push(info);
    }
    fn names(n: &[PlaylistNode], prefix: &str, out: &mut Vec<String>) {
        for x in n {
            match x {
                PlaylistNode::Folder(f) => names(&f.children, &format!("{prefix}{} / ", f.name), out),
                PlaylistNode::Playlist(p) => out.push(format!("{prefix}{}", p.name)),
            }
        }
    }
    let mut pl = vec![];
    names(&playlists, "", &mut pl);
    let mut pl_tracks = serde_json::Map::new();
    fn ids(n: &[PlaylistNode], out: &mut Vec<(String, PlaylistTreeNodeId)>) {
        for x in n { match x { PlaylistNode::Folder(f) => ids(&f.children, out), PlaylistNode::Playlist(p) => out.push((p.name.clone(), p.id)) } }
    }
    let mut pids = vec![];
    ids(&playlists, &mut pids);
    for (name, id) in pids {
        let t = ex.playlist_tracks(id).map_err(|e| format!("playlist tracks: {e}"))?;
        pl_tracks.insert(name, serde_json::json!(t.iter().map(|x| x.0).collect::<Vec<_>>()));
    }
    Ok(serde_json::json!({ "ok": errors.is_empty(), "tracks": list, "playlists": pl, "playlist_tracks": pl_tracks, "errors": errors }))
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    let result = match (args.get(1).map(String::as_str), args.get(2)) {
        (Some("export"), Some(m)) => export(m),
        (Some("verify"), Some(r)) => verify(r),
        (Some("anlz-folder"), Some(p)) => Ok(serde_json::json!({ "folder": anlz_folder(p) })),
        _ => Err("usage: VegaUsbExport export <manifest.json> | verify <usb root> | anlz-folder <device path>".to_string()),
    };
    match result {
        Ok(v) => println!("{v}"),
        Err(e) => {
            println!("{}", serde_json::json!({ "ok": false, "error": e }));
            std::process::exit(1);
        }
    }
}
