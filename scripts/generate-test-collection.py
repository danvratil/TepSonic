#!/usr/bin/env python3
"""
Generate a fake MP3 music library for testing TepSonic's collection scanner.

Creates short silent MP3 files with ID3v2 metadata (artist, album, title, genre,
year, track number) in a typical Artist/Album/ layout. Requires ffmpeg.

Usage:
    ./scripts/generate-test-collection.py
    ./scripts/generate-test-collection.py -o /tmp/tepsonic-test-music --clean
    ./scripts/generate-test-collection.py --duration 2 --seed 42
"""

from __future__ import annotations

import argparse
import random
import re
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path


# Curated fake catalog: artist -> [(album, genre, year, [track titles]), ...]
CATALOG: dict[str, list[tuple[str, str, int, list[str]]]] = {
    "The Velvet Comets": [
        ("Neon Horizons", "Rock", 2018, [
            "Starlight Drive", "Midnight Static", "Glass Cathedral",
            "Borrowed Time", "Echo Chamber", "Paper Satellites",
            "Northern Lights", "Fault Lines", "Last Transmission",
        ]),
        ("Rust & Rain", "Rock", 2021, [
            "Iron Orchard", "River of Sparks", "Ghost Frequency",
            "Broken Compass", "Ash and Amber", "Signal Fire",
            "Hollow Crown", "Dust Meridian",
        ]),
    ],
    "Luna Park Ensemble": [
        ("Moonlit Arcade", "Jazz", 2015, [
            "Blue Velvet Lobby", "Coin-Op Serenade", "After Hours Waltz",
            "Neon Nocturne", "Ticket Stub Blues", "Carousel in C Minor",
            "Smoke Ring Rag", "Closing Time Lullaby",
        ]),
        ("Sidewalk Constellations", "Jazz", 2019, [
            "Puddle Reflections", "Streetlamp Sonata", "Corner Store Calypso",
            "Raincoat Rhapsody", "Bus Stop Ballad", "Late Train Home",
        ]),
    ],
    "Circuit Saints": [
        ("Binary Cathedral", "Electronic", 2017, [
            "Boot Sequence Hymn", "Packet Loss Prayer", "Firewall Psalm",
            "Daemon Waltz", "Kernel Panic Lullaby", "Checksum Carol",
            "Null Pointer Nocturne", "Stack Overflow Suite",
        ]),
        ("Voltage Gardens", "Electronic", 2020, [
            "Capacitor Bloom", "Resistor Meadow", "Inductor Ivy",
            "Ground Loop Grove", "Oscillator Orchard", "Waveform Willow",
            "Harmonic Hedge", "Feedback Fern",
        ]),
        ("Firmware Fantasies", "Electronic", 2023, [
            "OTA Update Dreams", "Sleep Mode Sonata", "Bluetooth Ballet",
            "Wi-Fi Wandering", "Cache Coherence", "Thread Pool Tango",
        ]),
    ],
    "Marigold & the Drifters": [
        ("Backroad Ballads", "Folk", 2016, [
            "Porch Light Promise", "Dusty Dashboard", "County Fair Farewell",
            "Hay Bale Hymn", "Two-Lane Lullaby", "Windmill Waltz",
            "Fence Post Fable", "Harvest Moon Homily",
        ]),
        ("Kitchen Table Sessions", "Folk", 2022, [
            "Mismatched Mugs", "Recipe Card Blues", "Radio Static Sunday",
            "Apron Strings", "Jam Jar Jubilee", "Window Herb Garden",
        ]),
    ],
    "Professor Quill & the Inkwells": [
        ("Theorem & Thunder", "Classical", 2014, [
            "Lemma in D Minor", "Conjecture Concerto", "Axiom Allegro",
            "Proof by Induction", "Corollary Cantata", "Hypothesis Hymn",
            "QED Quadrille",
        ]),
        ("Chalkboard Symphonies", "Classical", 2018, [
            "Eraser Overture", "Margin Notes Minuet", "Footnote Fugue",
            "Bibliography Ballad", "Appendix Aria", "Index Interlude",
        ]),
    ],
    "DJ Subwoofer Panda": [
        ("Bamboo Basslines", "Hip-Hop", 2019, [
            "Sprout City Shuffle", "Dim Sum Drop", "Steamed Beat Bun",
            "Wok This Way", "Noodle Nudge", "Tea House Tempo",
            "Fortune Cookie Flow", "Chopstick Chop",
        ]),
        ("Panda Express Yourself", "Hip-Hop", 2022, [
            "Orange Chicken Anthem", "Kung Pao Kick", "Fried Rice Freestyle",
            "Soy Sauce Swagger", "Egg Roll Echo", "Lo Mein Loop",
        ]),
    ],
    "The Amber Archives": [
        ("Fossil Frequencies", "Indie", 2017, [
            "Amber Afternoon", "Trilobite Tango", "Petrified Playlist",
            "Resin Reverie", "Jurassic Jukebox", "Copal Carousel",
            "Sap Song", "Prehistoric Pop",
        ]),
        ("Museum After Dark", "Indie", 2021, [
            "Velvet Rope Vibes", "Docent Disco", "Exhibit Exit",
            "Gift Shop Groove", "Security Shuffle", "Closing Bell Boogie",
        ]),
    ],
    "Solar Flare Choir": [
        ("Coronal Mass Ejection", "Ambient", 2016, [
            "Photosphere Drift", "Chromosphere Chant", "Prominence Prayer",
            "Heliosphere Hum", "Magnetosphere Meditation", "Sunspot Serenity",
        ]),
        ("Aurora Protocol", "Ambient", 2020, [
            "Magnetic Reconnection", "Particle Rain", "Ionospheric Idle",
            "Polar Crown", "Green Curtain", "Dawn Chorus",
            "Latitudinal Lull", "Equinox Emission",
        ]),
    ],
    "Captain Rustbucket": [
        ("Salty Synthesizers", "Synthwave", 2018, [
            "Harbor Hologram", "Dockside Drive", "Buoy Beacon",
            "Tidal Tracker", "Anchor Array", "Lighthouse Loop",
            "Foghorn Frequency", "Marina Mirage",
        ]),
        ("Nautical Night Shift", "Synthwave", 2023, [
            "Deckhand Disco", "Cargo Hold Calypso", "Starboard Strobe",
            "Port Side Pulse", "Crow's Nest Cascade", "Galley Glitch",
        ]),
    ],
    "The Paper Moons": [
        ("Origami Orbits", "Pop", 2015, [
            "Folded Futures", "Creased Constellations", "Paper Plane Parade",
            "Scissor Skyline", "Glue Stick Galaxy", "Cardstock Carousel",
            "Envelope Eclipse", "Stapler Stardust",
        ]),
        ("Collage Carousel", "Pop", 2019, [
            "Magazine Mosaic", "Scrapbook Sky", "Polaroid Pivot",
            "Washi Tape Waltz", "Sticker Star", "Cutout Constellation",
        ]),
        ("Tape & Twine", "Pop", 2022, [
            "Masking Tape Moon", "Twine Tether", "Parcel Post Pop",
            "Brown Paper Ballad", "Bubble Wrap Bounce", "Return Label Rhapsody",
        ]),
    ],
    "Hexadecimal Harmonics": [
        ("0xBEATS", "Techno", 2017, [
            "0x00 Intro", "0x1A Shuffle", "0x2F Drop", "0x3C Loop",
            "0x4B Break", "0x5E Rise", "0x6D Peak", "0x7F Fade",
            "0x8A Outro",
        ]),
        ("Buffer Overflow Ball", "Techno", 2021, [
            "Malloc Mambo", "Free List Foxtrot", "Heap Heap Hooray",
            "Segment Fault Samba", "Pointer Pivot", "Endian Exchange",
        ]),
    ],
    "Whispering Pines Trio": [
        ("Needle & Resin", "Acoustic", 2016, [
            "Pinecone Prelude", "Sapling Serenade", "Root System Rhyme",
            "Canopy Canticle", "Forest Floor Folk", "Moss Mat Minuet",
        ]),
        ("Campfire Calculus", "Acoustic", 2020, [
            "Logarithm Logs", "Kindling Kindness", "Ember Equation",
            "Smoke Signal Sonnet", "Marshmallow Matrix", "Tent Pole Theorem",
        ]),
    ],
}

# A compilation album with multiple artists (same album name, different track artists).
COMPILATION = (
    "Various Artists",
    "City Sounds Vol. 1",
    "Compilation",
    2019,
    [
        ("The Velvet Comets", "Skyline Static"),
        ("Luna Park Ensemble", "Platform Three"),
        ("Circuit Saints", "Subway Sync"),
        ("Marigold & the Drifters", "Busker's Bridge"),
        ("DJ Subwoofer Panda", "Metro Munchies"),
        ("The Paper Moons", "Ticket to Tomorrow"),
        ("Captain Rustbucket", "Ferry Frequency"),
        ("Solar Flare Choir", "Rush Hour Radiance"),
        ("Hexadecimal Harmonics", "Transfer Tango"),
        ("Whispering Pines Trio", "Park Bench Prelude"),
    ],
)

# Edge-case tracks for testing fallback behaviour in CollectionBuilder.
EDGE_CASES = [
    ("edge_cases/no_artist", "", "Orphan Album", "Untitled Track", "Unknown", 0, 1),
    ("edge_cases/no_album", "Mystery Performer", "", "Song Without Album", "Experimental", 2024, 1),
    ("edge_cases/no_title", "Anonymous Band", "Blank Titles", "", "Test", 2023, 5),
]


@dataclass(frozen=True)
class TrackSpec:
    rel_path: Path
    artist: str
    album: str
    title: str
    genre: str
    year: int
    track_no: int
    track_total: int


def slugify(text: str) -> str:
    text = text.strip().lower()
    text = re.sub(r"[^\w\s-]", "", text)
    text = re.sub(r"[-\s]+", "-", text)
    return text.strip("-") or "track"


def check_ffmpeg() -> str:
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        sys.exit("ffmpeg not found in PATH. Install ffmpeg and try again.")
    return ffmpeg


def build_track_list(include_edge_cases: bool) -> list[TrackSpec]:
    tracks: list[TrackSpec] = []

    for artist, albums in CATALOG.items():
        for album, genre, year, titles in albums:
            total = len(titles)
            for idx, title in enumerate(titles, start=1):
                filename = f"{idx:02d} - {title}.mp3"
                rel_path = Path(artist) / album / filename
                tracks.append(TrackSpec(rel_path, artist, album, title, genre, year, idx, total))

    comp_artist, comp_album, comp_genre, comp_year, comp_tracks = COMPILATION
    total = len(comp_tracks)
    for idx, (track_artist, title) in enumerate(comp_tracks, start=1):
        filename = f"{idx:02d} - {title}.mp3"
        rel_path = Path(comp_artist) / comp_album / filename
        tracks.append(
            TrackSpec(rel_path, track_artist, comp_album, title, comp_genre, comp_year, idx, total)
        )

    if include_edge_cases:
        for rel, artist, album, title, genre, year, track_no in EDGE_CASES:
            filename = "01 - edge-case.mp3" if not title else f"01 - {slugify(title)}.mp3"
            tracks.append(
                TrackSpec(Path(rel) / filename, artist, album, title, genre, year, track_no, 1)
            )

    return tracks


def create_mp3(
    ffmpeg: str,
    output: Path,
    *,
    duration: float,
    bitrate: int,
    artist: str,
    album: str,
    title: str,
    genre: str,
    year: int,
    track_no: int,
    track_total: int,
    quiet: bool,
) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)

    metadata = [
        "-metadata", f"artist={artist}",
        "-metadata", f"album={album}",
        "-metadata", f"title={title}",
        "-metadata", f"genre={genre}",
        "-metadata", f"track={track_no}/{track_total}",
    ]
    if year > 0:
        metadata.extend(["-metadata", f"date={year}"])

    cmd = [
        ffmpeg,
        "-y",
        "-hide_banner",
        "-loglevel", "error" if quiet else "warning",
        "-f", "lavfi",
        "-i", f"anullsrc=r=44100:cl=stereo",
        "-t", str(duration),
        "-c:a", "libmp3lame",
        "-b:a", f"{bitrate}k",
        "-id3v2_version", "3",
        *metadata,
        str(output),
    ]

    subprocess.run(cmd, check=True)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Generate fake MP3 files with metadata for TepSonic collection testing.",
    )
    parser.add_argument(
        "-o", "--output",
        type=Path,
        default=Path("test-music-library"),
        help="Output directory (default: ./test-music-library)",
    )
    parser.add_argument(
        "--duration",
        type=float,
        default=1.0,
        help="Length of each track in seconds (default: 1)",
    )
    parser.add_argument(
        "--bitrate",
        type=int,
        default=128,
        help="MP3 bitrate in kbps (default: 128)",
    )
    parser.add_argument(
        "--seed",
        type=int,
        default=None,
        help="Random seed (only affects optional shuffling; catalog order is fixed)",
    )
    parser.add_argument(
        "--clean",
        action="store_true",
        help="Remove the output directory before generating files",
    )
    parser.add_argument(
        "--no-edge-cases",
        action="store_true",
        help="Skip edge-case files (missing artist/album/title)",
    )
    parser.add_argument(
        "-q", "--quiet",
        action="store_true",
        help="Suppress ffmpeg warnings",
    )
    parser.add_argument(
        "-n", "--dry-run",
        action="store_true",
        help="Print planned files without creating them",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    ffmpeg = check_ffmpeg()

    if args.seed is not None:
        random.seed(args.seed)

    output_dir = args.output.resolve()
    if args.clean and output_dir.exists() and not args.dry_run:
        shutil.rmtree(output_dir)

    tracks = build_track_list(include_edge_cases=not args.no_edge_cases)

    artists = {t.artist for t in tracks if t.artist}
    albums = {(t.artist, t.album) for t in tracks if t.album}
    print(f"Planned library: {len(tracks)} tracks, {len(artists)} artists, {len(albums)} albums")
    print(f"Output: {output_dir}")

    if args.dry_run:
        for track in tracks:
            print(f"  {track.rel_path}  [{track.artist} / {track.album} / {track.title}]")
        return 0

    created = 0
    for track in tracks:
        dest = output_dir / track.rel_path
        try:
            create_mp3(
                ffmpeg,
                dest,
                duration=args.duration,
                bitrate=args.bitrate,
                artist=track.artist,
                album=track.album,
                title=track.title,
                genre=track.genre,
                year=track.year,
                track_no=track.track_no,
                track_total=track.track_total,
                quiet=args.quiet,
            )
            created += 1
            if created % 25 == 0 or created == len(tracks):
                print(f"  created {created}/{len(tracks)} ...")
        except subprocess.CalledProcessError as exc:
            print(f"ffmpeg failed for {dest}: {exc}", file=sys.stderr)
            return 1

    print(f"Done. {created} MP3 files in {output_dir}")
    print()
    print("Add this folder to TepSonic collections (Settings -> Collections) and rescan.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())