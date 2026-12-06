#!/usr/bin/env python3
"""extract_dump.py DUMP OUT_DIR: the files the port reads from the player's own decrypted dump.

DUMP is a decrypted .3ds/.cci cartridge image, or a folder that already holds code.bin (the
decompressed ExeFS .code), exheader.bin, romfs.bin and exefs/{icon,banner,logo}. Writes OUT_DIR/
code.bin, exheader.bin, romfs.bin, exefs/*, icon.jpg (the dump's own 48x48 icon at 256x256 for the
homebrew menu) and title.txt (the dump's English title), after checking the version against
supported.json. There is no decryption here: an encrypted image is refused.
"""
import hashlib
import json
import shutil
import struct
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "tools" / "sm3dl_release"))
import ctr_rom  # noqa: E402  (decrypted images only, no keys)

MEDIA_UNIT = 0x200


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def extract_exefs_files(rom: Path, out: Path) -> None:
    """icon, banner and logo from the application partition's ExeFS (the .code section is
    extracted, decompressed, by ctr_rom)."""
    with rom.open("rb") as stream:
        layout = ctr_rom._find_title_layout(stream, rom.stat().st_size)
        stream.seek(layout.partition_base)
        ncch = stream.read(0x200)
        exefs_offset = layout.partition_base + struct.unpack_from("<I", ncch, 0x1A0)[0] * MEDIA_UNIT
        stream.seek(exefs_offset)
        header = stream.read(0x200)
        (out / "exefs").mkdir(parents=True, exist_ok=True)
        for index in range(10):
            name, offset, size = struct.unpack_from("<8sII", header, index * 16)
            name = name.rstrip(b"\0").decode("ascii", "replace")
            if not name or size == 0 or name == ".code":
                continue
            stream.seek(exefs_offset + 0x200 + offset)
            (out / "exefs" / name).write_bytes(stream.read(size))


def write_icon_and_title(out: Path) -> None:
    smdh = (out / "exefs" / "icon").read_bytes()
    if smdh[:4] != b"SMDH":
        raise SystemExit("the dump's icon has no SMDH header")
    title = smdh[8 + 0x200:8 + 0x200 + 0x80].decode("utf-16-le").split("\0")[0].strip()
    (out / "title.txt").write_text(title.title() if title.isupper() else title)
    # The large icon: 48x48 RGB565 in 8x8 tiles, pixels of a tile in Morton order.
    data = smdh[0x24C0:0x24C0 + 48 * 48 * 2]
    pixels = [(0, 0, 0)] * (48 * 48)
    index = 0
    for tile_y in range(0, 48, 8):
        for tile_x in range(0, 48, 8):
            for morton in range(64):
                x = sum(((morton >> (2 * bit)) & 1) << bit for bit in range(3))
                y = sum(((morton >> (2 * bit + 1)) & 1) << bit for bit in range(3))
                value = struct.unpack_from("<H", data, index * 2)[0]
                index += 1
                r, g, b = (value >> 11) & 31, (value >> 5) & 63, value & 31
                pixels[(tile_y + y) * 48 + tile_x + x] = (r * 255 // 31, g * 255 // 63, b * 255 // 31)
    from PIL import Image
    image = Image.new("RGB", (48, 48))
    image.putdata(pixels)
    image.resize((256, 256), Image.LANCZOS).save(out / "icon.jpg", quality=92)


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__)
        return 64
    dump, out = Path(sys.argv[1]).expanduser(), Path(sys.argv[2]).expanduser()
    if out.exists():
        shutil.rmtree(out)
    if dump.is_dir():
        out.mkdir(parents=True)
        for name in ("code.bin", "exheader.bin", "romfs.bin"):
            if not (dump / name).is_file():
                raise SystemExit(f"{dump} has no {name}")
            shutil.copyfile(dump / name, out / name)
        shutil.copytree(dump / "exefs", out / "exefs")
    else:
        try:
            ctr_rom.extract_decrypted_rom(dump, out, require_rom_suffix=False)
        except ctr_rom.CtrRomError as error:
            raise SystemExit(f"cannot read {dump}: {error}\n(the kit needs a decrypted .3ds/.cci; "
                             "see kit/README.md)")
        extract_exefs_files(dump, out)
    supported = json.loads((HERE / "supported.json").read_text())["versions"]
    code, exheader = sha256(out / "code.bin"), sha256(out / "exheader.bin")
    match = [v for v in supported if v["code_sha256"] == code and v["exheader_sha256"] == exheader]
    if not match:
        raise SystemExit(f"this game version is not supported yet (code.bin sha256 {code});\n"
                         "supported: " + "; ".join(v["name"] for v in supported))
    write_icon_and_title(out)
    print(f"dump: {match[0]['name']}, title '{(out / 'title.txt').read_text()}'")
    return 0


if __name__ == "__main__":
    sys.exit(main())
