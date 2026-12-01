"""Exercise the production timed input, training queue and EOF flush with a burst of H.264 frames."""

import argparse
import csv
from pathlib import Path
import re
import socket
import struct
import subprocess
import tempfile


def check(engine):
    # 1080 pixels exercises padded BGR rows. A still source produces genuine
    # identical pictures with distinct timestamps, even when delivered in a burst.
    stream = subprocess.check_output([
        "ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i", "color=green:s=1080x240:r=60",
        "-frames:v", "90", "-c:v", "libx264", "-preset", "ultrafast",
        "-x264-params", "aud=1:bframes=0", "-f", "h264", "pipe:1",
    ])
    starts = [m.start() for m in re.finditer(b"\x00\x00\x00\x01\x09", stream)]
    assert len(starts) == 90
    times = [round(i * 1_000_000 / 60) for i in range(len(starts))]
    times[45] = times[44]
    with tempfile.TemporaryDirectory() as directory, socket.socket() as server:
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            server.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        else:
            server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        server.bind(("127.0.0.1", 27184))
        server.listen()
        server.settimeout(15)
        app = subprocess.Popen([str(engine.resolve()), "--scrcpy-timed", "--live-calibrate", directory])
        try:
            connection, _ = server.accept()
            with connection:
                for start, end, pts in zip(starts, starts[1:] + [len(stream)], times):
                    connection.sendall(struct.pack(">QI", pts, end - start) + stream[start:end])
            assert app.wait(timeout=30) == 0
        finally:
            if app.poll() is None:
                app.kill()
                app.wait()

        (log,) = Path(directory).glob("sessions/*/timing/frames.csv")
        with log.open(newline="") as handle:
            rows = list(csv.DictReader(handle))
        expected = sorted(set(times))
        assert [int(row["capture_pts_us"]) for row in rows] == expected
        assert [int(row["sequence"]) for row in rows] == list(range(1, len(expected) + 1))
        assert any(row["same_pixels"] == "1" for row in rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    check(parser.parse_args().engine)
