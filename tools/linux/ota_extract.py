#!/usr/bin/env python3
"""Pure-Python Linux extractor for Apple OTA payloadv2 (pbzx + YAA1 Apple Archive).

Usage:
  ota_extract.py <ota.zip> <regex_pattern> <out_dir>

Reads AssetData/payloadv2/payload.000 .. payload.NNN from <ota.zip>, decompresses
pbzx blocks (xz or raw), streams YAA1 Apple Archive entries without buffering the
whole OS in RAM, and extracts directories, regular files, and symlinks matching
<regex_pattern> into <out_dir>.
"""
import lzma
import os
import re
import shutil
import struct
import sys
import zipfile


def iter_pbzx_chunks(fobj):
    header = fobj.read(12)
    if len(header) < 12 or header[:4] != b'pbzx':
        raise ValueError(f'not a pbzx stream (got {header[:4]!r})')
    _chunk_size = struct.unpack_from('>Q', header, 4)[0]
    while True:
        blk = fobj.read(16)
        if not blk:
            break
        if len(blk) < 16:
            break
        flags, length = struct.unpack_from('>QQ', blk, 0)
        data = fobj.read(length)
        if len(data) < length:
            raise EOFError('truncated pbzx chunk')
        if data[:6] == b'\xfd7zXZ\x00':
            yield lzma.decompress(data)
        else:
            yield data


class ByteStream:
    """Buffered stream over an iterator of byte chunks."""
    def __init__(self, chunks):
        self._chunks = iter(chunks)
        self._buf = bytearray()
        self._pos = 0
        self._eof = False

    def _fill(self, need):
        while len(self._buf) - self._pos < need and not self._eof:
            if self._pos > 1 << 20:
                del self._buf[:self._pos]
                self._pos = 0
            try:
                c = next(self._chunks)
                self._buf.extend(c)
            except StopIteration:
                self._eof = True

    def read_exact(self, n):
        self._fill(n)
        avail = len(self._buf) - self._pos
        if avail < n:
            return None
        out = bytes(self._buf[self._pos:self._pos + n])
        self._pos += n
        return out

    def copy_to(self, n, out_fobj):
        rem = n
        while rem > 0:
            avail = len(self._buf) - self._pos
            if avail == 0:
                self._fill(1)
                avail = len(self._buf) - self._pos
                if avail == 0:
                    raise EOFError('truncated YAA1 data payload')
            take = min(rem, avail)
            if out_fobj is not None:
                out_fobj.write(self._buf[self._pos:self._pos + take])
            self._pos += take
            rem -= take

    def skip(self, n):
        self.copy_to(n, None)


def parse_yaa_header(hdr):
    q = 0
    end = len(hdr)
    entry_type = None
    path = None
    link_target = None
    mode = None
    dat_len = 0
    blobs = []

    while q + 4 <= end:
        tag = hdr[q:q + 3].decode('ascii', errors='replace')
        typ = chr(hdr[q + 3])
        q += 4
        if typ == '1':
            v = hdr[q]
            q += 1
            if tag == 'TYP':
                entry_type = chr(v)
        elif typ == '2':
            v = struct.unpack_from('<H', hdr, q)[0]
            q += 2
            if tag == 'MOD':
                mode = v
        elif typ == '4':
            v = struct.unpack_from('<I', hdr, q)[0]
            q += 4
            if tag == 'MOD':
                mode = v
        elif typ == '8':
            q += 8
        elif typ == 'P':
            n = struct.unpack_from('<H', hdr, q)[0]
            q += 2
            s = hdr[q:q + n].decode('utf-8', errors='surrogateescape')
            q += n
            if tag == 'PAT':
                path = s
            elif tag == 'LNK':
                link_target = s
        elif typ == 'S':
            q += 8
        elif typ == 'T':
            q += 12
        elif typ == 'A':
            v = struct.unpack_from('<H', hdr, q)[0]
            q += 2
            if tag == 'DAT':
                dat_len = v
            else:
                blobs.append(v)
        elif typ == 'B':
            v = struct.unpack_from('<I', hdr, q)[0]
            q += 4
            if tag == 'DAT':
                dat_len = v
            else:
                blobs.append(v)
        elif typ == 'C':
            v = struct.unpack_from('<Q', hdr, q)[0]
            q += 8
            if tag == 'DAT':
                dat_len = v
            else:
                blobs.append(v)
        elif typ == 'F':
            pass
        elif typ == 'G':
            pass
        elif typ == 'H':
            q += 4
        elif typ == 'I':
            q += 20
        elif typ == 'J':
            q += 32
        elif typ == 'K':
            q += 48
        elif typ == 'L':
            q += 64
        else:
            raise ValueError(f'unknown YAA1 field {tag}{typ} at offset {q - 4}')
    return entry_type, path, link_target, mode, dat_len, blobs


def extract_payload(stream, pattern, out_dir, stats):
    while True:
        prefix = stream.read_exact(6)
        if prefix is None:
            break
        if prefix[:4] != b'YAA1':
            raise ValueError(f'lost YAA1 sync (got {prefix!r})')
        hlen = struct.unpack_from('<H', prefix, 4)[0]
        hdr = stream.read_exact(hlen - 6)
        if hdr is None:
            raise EOFError('truncated YAA1 header')
        entry_type, path, link_target, mode, dat_len, blobs = parse_yaa_header(hdr)

        rel = path.lstrip('./') if path else ''
        if path and path.startswith('./'):
            rel = path[2:]
        matched = bool(rel and pattern.search(rel))

        if matched:
            dst = os.path.join(out_dir, rel)
            if entry_type == 'D':
                os.makedirs(dst, exist_ok=True)
                stats['dirs'] += 1
            elif entry_type == 'L' and link_target is not None:
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                if os.path.lexists(dst):
                    os.unlink(dst)
                os.symlink(link_target, dst)
                stats['links'] += 1
            elif entry_type == 'F':
                os.makedirs(os.path.dirname(dst), exist_ok=True)
                with open(dst, 'wb') as out_f:
                    stream.copy_to(dat_len, out_f)
                if mode is not None:
                    try:
                        os.chmod(dst, mode & 0o777)
                    except OSError:
                        pass
                stats['files'] += 1
                dat_len = 0
        if dat_len:
            stream.skip(dat_len)
        for bl in blobs:
            if bl:
                stream.skip(bl)


def apply_links_txt(zf, pattern, out_dir):
    """Materialize hardlinks from AssetData/payloadv2/links.txt whose target was extracted."""
    if 'AssetData/payloadv2/links.txt' not in zf.namelist():
        return 0
    created = 0
    cur_src = None
    with zf.open('AssetData/payloadv2/links.txt', 'r') as lf:
        for raw in lf:
            line = raw.decode('utf-8', errors='surrogateescape').rstrip('\r\n')
            if not line:
                continue
            if line.startswith('='):
                cur_src = line[1:].lstrip('/')
            elif line.startswith('+') and cur_src:
                dst_rel = line[1:].lstrip('/')
                if not pattern.search(dst_rel):
                    continue
                src_abs = os.path.join(out_dir, cur_src)
                dst_abs = os.path.join(out_dir, dst_rel)
                if os.path.exists(src_abs) and not os.path.lexists(dst_abs):
                    os.makedirs(os.path.dirname(dst_abs), exist_ok=True)
                    try:
                        os.link(src_abs, dst_abs)
                    except OSError:
                        shutil.copy2(src_abs, dst_abs)
                    created += 1
    return created


def main(argv):
    if len(argv) != 3:
        sys.exit('usage: ota_extract.py <ota.zip> <regex_pattern> <out_dir>')
    ota_path, pat_str, out_dir = argv
    pattern = re.compile(pat_str)
    os.makedirs(out_dir, exist_ok=True)
    stats = {'files': 0, 'dirs': 0, 'links': 0}

    with zipfile.ZipFile(ota_path, 'r') as zf:
        payloads = sorted(
            n for n in zf.namelist()
            if re.match(r'^AssetData/payloadv2/payload\.\d+$', n)
        )
        if not payloads:
            sys.exit('no AssetData/payloadv2/payload.* found in OTA')
        for name in payloads:
            print(f'scanning {name}...', flush=True)
            with zf.open(name, 'r') as pf:
                stream = ByteStream(iter_pbzx_chunks(pf))
                extract_payload(stream, pattern, out_dir, stats)
        nlinks = apply_links_txt(zf, pattern, out_dir)

    print(f"extracted {stats['files']} files, {stats['dirs']} dirs, {stats['links']} symlinks, {nlinks} hardlinks")
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
