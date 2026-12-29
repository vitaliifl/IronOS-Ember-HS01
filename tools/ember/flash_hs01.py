#!/usr/bin/env python3
"""Flash a FNIRSI HS-01 .s19 file through the stock USB bootloader on Linux."""
import argparse
import hashlib
from pathlib import Path

try:
    import serial
    from serial.tools import list_ports
except ImportError as exc:
    raise SystemExit("Install pySerial for Python 3 (see README, Linux section).") from exc


# Both files can be named HS01_V03.s19. Identify them by content, not filename.
IMAGES = {
    "93aec8a2f3b43246ec15c7b444beb6428ea79dfc2a0700c7643354603c4b356e": "Ember 0.3 RC",
    "a231b573ef42e27689f814283ed1b3f5e1795aec59c73bcd588e1452dc015a55": "FNIRSI HS-01 V0.3 (stock)",
}
HEADER_SHA256 = "7a3740969c2c37975638ffe2f011d8fb0dd1e63aef8d5d497d2ee5791007f622"
BLOCK_SIZE = 32
IMAGE_SIZE = 73384


def read_image(path, expected):
    with path.open("rb") as f:
        image = f.read(IMAGE_SIZE + 1)
    if (len(image) != IMAGE_SIZE or hashlib.sha256(image[:32]).hexdigest() != HEADER_SHA256
            or image[32:64] != image[64:96]):
        raise ValueError("Not an HS-01 V0.3-format file. Use a packed .s19, not a raw .bin.")
    digest = hashlib.sha256(image).hexdigest()
    if expected is not None and digest != expected.lower():
        raise ValueError("SHA-256 mismatch")
    if digest not in IMAGES and not expected:
        raise ValueError("Unknown image. For a trusted local build, supply its expected --sha256.")
    print(f"{IMAGES.get(digest, 'Custom HS-01 build')}: {path}\nSHA-256: {digest}", flush=True)
    return image


def find_port():
    ports = [p.device for p in list_ports.comports()
             if (p.vid, p.pid, p.manufacturer, p.product) == (0x1A86, 0x5722, "QPLINK", "QPUC0")]
    if not ports:
        raise ValueError("HS-01 bootloader not found. Hold the button nearest the tip while connecting USB.")
    if len(ports) != 1:
        raise ValueError("Multiple matching devices. Connect only one HS-01.")
    return ports[0]


def send(port, command, seq, data=b""):
    body = bytes([command]) + seq.to_bytes(2, "little") + bytes([len(data)]) + data
    packet = body + bytes([sum(body) & 255])
    if port.write(packet) != len(packet):
        raise OSError(f"Short write at packet {seq}")


def exchange(port, command, seq, data=b""):
    send(port, command, seq, data)
    reply = port.read(5)
    ack = bytes([command + 1]) + seq.to_bytes(2, "little") + b"\x00"
    if reply != ack + bytes([sum(ack) & 255]):
        raise OSError(f"Bad acknowledgement at packet {seq}: {reply.hex() or 'timeout'}")


def transfer(port, image):
    for seq in (1, 2):
        exchange(port, 0x00, seq)
    print(f"HS-01 bootloader responded on {port.port}", flush=True)
    if image is None:
        return

    count = (len(image) + BLOCK_SIZE - 1) // BLOCK_SIZE
    for seq in range(count):
        offset = seq * BLOCK_SIZE
        exchange(port, 0x10, seq, image[offset:offset + BLOCK_SIZE])
        if (seq + 1) % 256 == 0 or seq + 1 == count:
            print(f"{seq + 1}/{count} blocks acknowledged", flush=True)

    # The HS-01 can leave USB immediately on start, before sending a reply.
    send(port, 0x20, count)
    try:
        port.read(5)
    except serial.SerialException:
        if Path(port.port).exists():
            raise
    print("Start requested. Check the display to confirm the firmware booted.")


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    actions = parser.add_mutually_exclusive_group(required=True)
    actions.add_argument("--check", action="store_true", help="Query the bootloader without flashing")
    actions.add_argument("--flash", type=Path, metavar="FILE.s19", help="Replace the installed firmware")
    parser.add_argument("--sha256", help="Expected SHA-256, required for custom builds")
    args = parser.parse_args()
    if args.check and args.sha256 is not None:
        parser.error("--sha256 requires --flash")
    try:
        image = read_image(args.flash, args.sha256) if args.flash else None
        with serial.Serial(find_port(), 12000000, timeout=1, write_timeout=2, exclusive=True) as port:
            transfer(port, image)
    except (OSError, ValueError) as exc:
        raise SystemExit(f"HS-01: {exc}") from exc


if __name__ == "__main__":
    main()
