#!/usr/bin/env python3
"""Generates dist/YngolsWake.esl — a minimal, zero-cell-edit Skyrim SE/AE Light Plugin
containing only script-free STAT fish records pointing to vanilla Skyrim.esm fish NIFs.

Why: Vanilla fish forms (CritterPondFish / CritterSalmon) are ACTI records with
CritterFish.psc attached, which spawns a separate Havok activation hitbox that fights
C++ boid movement and leaves ghost "[E] Catch Salmon" prompts in empty water.
Pure STAT records have zero Papyrus scripts and zero activation prompts.
"""

import struct
from pathlib import Path


def make_subrecord(sig: bytes, data: bytes) -> bytes:
    assert len(sig) == 4
    return sig + struct.pack("<H", len(data)) + data


def make_cstring(s: str) -> bytes:
    return s.encode("ascii") + b"\x00"


def make_record(sig: bytes, form_id: int, flags: int, subrecords: list[bytes]) -> bytes:
    assert len(sig) == 4
    body = b"".join(subrecords)
    # Skyrim SE TES4/record header is 24 bytes:
    # 4s sig, I dataSize, I flags, I formID, I timestamp/vc1, H version(44), H unknown
    header = struct.pack("<4sIIIIHH", sig, len(body), flags, form_id, 0, 44, 0)
    return header + body


def make_stat_record(form_id: int, editor_id: str, model_path: str, bound_xyz: tuple[int, int, int] = (16, 24, 10)) -> bytes:
    bx, by, bz = bound_xyz
    obnd = struct.pack("<hhhhhh", -bx, -by, -bz, bx, by, bz)
    # DNAM for STAT: float maxAngle (90.0), uint32 directionalMaterialFormID (0)
    dnam = struct.pack("<fI", 90.0, 0)
    subs = [
        make_subrecord(b"EDID", make_cstring(editor_id)),
        make_subrecord(b"OBND", obnd),
        make_subrecord(b"MODL", make_cstring(model_path)),
        make_subrecord(b"DNAM", dnam),
    ]
    return make_record(b"STAT", form_id, 0, subs)


def make_grup(label: bytes, records: list[bytes]) -> bytes:
    assert len(label) == 4
    body = b"".join(records)
    # GRUP header is 24 bytes: 4s 'GRUP', I groupSize (including 24b header), 4s label, I groupType(0), I stamp, I unknown
    header = struct.pack("<4sI4sIII", b"GRUP", 24 + len(body), label, 0, 0, 0)
    return header + body


def build_esl(out_path: Path) -> None:
    fish_defs = [
        (0x00000800, "YW_Fish_Pond02",   r"Critters\Fish\Pond Fish\PondFish02.nif"),
        (0x00000801, "YW_Fish_Pond03",   r"Critters\Fish\Pond Fish\PondFish03.nif"),
        (0x00000802, "YW_Fish_Pond04",   r"Critters\Fish\Pond Fish\PondFish04.nif"),
        (0x00000803, "YW_Fish_Pond05",   r"Critters\Fish\Pond Fish\PondFish05.nif"),
        (0x00000804, "YW_Fish_Salmon01", r"Critters\Fish\Salmon\Salmon01.nif"),
        (0x00000805, "YW_Fish_Salmon02", r"Critters\Fish\Salmon\Salmon02.nif"),
    ]

    stat_records = [make_stat_record(fid, edid, nif) for fid, edid, nif in fish_defs]
    stat_grup = make_grup(b"STAT", stat_records)

    # HEDR: float version (1.70), uint32 numRecords (stat records + 1 GRUP), uint32 nextObjectID
    num_records = len(stat_records) + 1
    next_object_id = 0x00000810
    hedr = struct.pack("<fII", 1.70, num_records, next_object_id)

    tes4_subs = [
        make_subrecord(b"HEDR", hedr),
        make_subrecord(b"CNAM", make_cstring("viryle")),
        make_subrecord(b"SNAM", make_cstring("Yngol's Wake - Script-free static fish forms (zero cell edits).")),
        make_subrecord(b"MAST", make_cstring("Skyrim.esm")),
        make_subrecord(b"DATA", struct.pack("<Q", 0)),
    ]
    # Flags: 0x00000201 = ESM + ESL (Light Master)
    tes4 = make_record(b"TES4", 0, 0x00000201, tes4_subs)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_bytes(tes4 + stat_grup)
    print(f"Wrote {out_path} ({out_path.stat().st_size} bytes, {len(stat_records)} STAT records)")


if __name__ == "__main__":
    repo_root = Path(__file__).resolve().parent.parent
    build_esl(repo_root / "dist" / "YngolsWake.esl")
