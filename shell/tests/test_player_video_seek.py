#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check paused seek frames and audio isolation through the player session protocol."""
import argparse
import mmap
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import time


PLAYER = Path(__file__).resolve().parents[2] / "ui/mainline-shell-player"


def wait_message(control, matches):
    until = time.monotonic() + 8
    while time.monotonic() < until:
        control.settimeout(max(0.01, until - time.monotonic()))
        data = control.recv(4096)
        assert data, "Player disconnected"
        if matches(data):
            return data
    raise AssertionError("Player did not send the expected session message")


def check_seek(control, frames, target, color):
    control.sendall(f"seek {target}\n".encode())
    wait_message(control, lambda data: data.startswith(f"state playing=0 position={target} ".encode()))
    message = wait_message(control, lambda data: data.startswith(b"frame "))
    expected_seq = int(message.split()[1])
    sequence, width, height, stride = struct.unpack_from("=4I", frames)
    assert (sequence, width, height) == (expected_seq, 96, 54)
    pixel = frames[16 + (height // 2) * stride + (width // 2) * 4:][:4]
    blue, green, red, _ = pixel
    channels = [red, green, blue]
    assert channels[color] > 220 and sum(channels) - channels[color] < 30, (target, channels)
    control.settimeout(0.2)
    try:
        extra = control.recv(4096)
    except TimeoutError:
        return
    raise AssertionError(f"Player kept producing messages during pause: {extra!r}")


def run(player, work):
    fixture = work / "segments.mkv"
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "color=red:s=96x54:r=8:d=3",
                    "-f", "lavfi", "-i", "color=blue:s=96x54:r=8:d=3", "-f", "lavfi", "-i",
                    "sine=frequency=440:sample_rate=48000:duration=6", "-filter_complex",
                    "[0:v][1:v]concat=n=2:v=1:a=0[v]", "-map", "[v]", "-map", "2:a", "-c:v", "mpeg4",
                    "-g", "8", "-pix_fmt", "yuv420p", "-c:a", "pcm_s16le", fixture], check=True, timeout=15)
    pcm = work / "recorded.s16"
    alsa = work / "alsa.conf"
    alsa.write_text(f'pcm.!default {{ type file slave.pcm {{ type null }} file "{pcm}" format "raw" }}\n')
    env = dict(os.environ, ALSA_CONFIG_PATH=str(alsa))
    control, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    with control, child, fixture.open("rb") as media, (work / "player.log").open("w+") as log:
        process = subprocess.Popen([player, "--session"], env=env, stdin=child, stderr=log)
        child.close()
        try:
            control.settimeout(8)
            message, fds, _, _ = socket.recv_fds(control, 4096, 1)
            assert message == b"shm\n" and len(fds) == 1
            try:
                frames = mmap.mmap(fds[0], 0, access=mmap.ACCESS_READ)
            finally:
                os.close(fds[0])
            with frames:
                control.sendall(b"video 96 54\n")
                socket.send_fds(control, [b"openfd-paused\n"], [media.fileno()])
                wait_message(control, lambda data: data.startswith(b"state playing=0 position=0 duration=6000 video=1"))
                check_seek(control, frames, 4500, 2)
                check_seek(control, frames, 1500, 0)
                check_seek(control, frames, 5999, 2)
                check_seek(control, frames, 1500, 0)
                check_seek(control, frames, 6000, 2)
                check_seek(control, frames, 4500, 2)
                assert not pcm.exists(), "Paused preview opened the ALSA output"
                control.sendall(b"play\n")
                state = wait_message(control, lambda data: data.startswith(b"state playing=1 position="))
                pos = int(state.split()[2].split(b"=")[1])
                assert 4400 <= pos <= 4600, state
                wait_message(control, lambda data: data == b"ended\n")
            control.sendall(b"quit\n")
            assert process.wait(timeout=4) == 0
            # The rest of the 48 kHz stereo track plays after resuming from 4.5 s.
            assert 4 * 48000 < pcm.stat().st_size < 8 * 48000
            print("Paused seeks refreshed frames including the clip tail without opening ALSA. Playback resumed at the target.")
        except Exception:
            log.seek(0)
            print(log.read()[-2000:])
            raise
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=4)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, default=PLAYER)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="mainline-seek-") as temporary:
        run(args.player.resolve(), Path(temporary))
