#!/usr/bin/env python3
"""Read-only rollback compatibility scan for an SMF charging journal.

Exit codes:
  0 = proven absence of any version-1 Release handoff record in all complete
      records; original smfd-prev is permitted after SMF is quiesced.
  1 = at least one complete record carries release_handoff_version=1;
      smfd-prev is forbidden; use the verified compatible rollback artifact.
  2 = read/parse uncertainty (I/O error, corrupt framing, CRC/JSON failure,
      or incomplete trailing frame); smfd-prev is excluded; preserve the file
      and stop for operator recovery.

The scanner opens the journal read-only and never truncates or edits it.
"""
import json
import struct
import sys
import zlib

HEADER_SIZE = 32
MAGIC = b"SMFJ"
MAX_RECORD = 1024 * 1024


def scan(path):
    try:
        with open(path, "rb") as f:
            data = f.read()
    except OSError as exc:
        return 2, "read_error: %s" % exc
    offset = 0
    records = 0
    markers = 0
    states = {}
    while offset < len(data):
        if len(data) - offset < HEADER_SIZE:
            return 2, "incomplete_header at offset %d (%d trailing bytes)" % (
                offset, len(data) - offset)
        header = data[offset:offset + HEADER_SIZE]
        if header[:4] != MAGIC:
            return 2, "invalid_magic at offset %d" % offset
        version = header[4]
        if version not in (1, 2):
            return 2, "unsupported_schema %d at offset %d" % (version, offset)
        length = struct.unpack(">I", header[8:12])[0]
        crc = struct.unpack(">I", header[12:16])[0]
        if length == 0 or length > MAX_RECORD:
            return 2, "invalid_length %d at offset %d" % (length, offset)
        end = offset + HEADER_SIZE + length
        if end > len(data):
            return 2, "incomplete_payload at offset %d" % offset
        payload = data[offset + HEADER_SIZE:end]
        if zlib.crc32(payload) & 0xFFFFFFFF != crc:
            return 2, "crc_mismatch at offset %d" % offset
        try:
            obj = json.loads(payload.decode("utf-8"))
        except (ValueError, UnicodeDecodeError) as exc:
            return 2, "json_parse_error at offset %d: %s" % (offset, exc)
        records += 1
        if obj.get("op_type") == 3 and obj.get("release_handoff_version") == 1:
            markers += 1
            key = str(obj.get("state"))
            states[key] = states.get(key, 0) + 1
        offset = end
    if markers:
        return 1, "v1_release_handoff_records=%d states=%s complete_records=%d" % (
            markers, json.dumps(states, sort_keys=True), records)
    return 0, "proven_absence complete_records=%d" % records


def main():
    if len(sys.argv) != 2:
        print("usage: journal-handoff-scan.py <charging.journal>", file=sys.stderr)
        return 2
    code, detail = scan(sys.argv[1])
    label = {0: "PROVEN_ABSENCE", 1: "V1_HANDOFF_PRESENT", 2: "SCAN_UNCERTAIN"}[code]
    print("%s %s" % (label, detail))
    return code


if __name__ == "__main__":
    sys.exit(main())
