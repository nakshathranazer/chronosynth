#!/usr/bin/env python3
# Stdlib-only peer for chronosynth_host_real.  No pyserial needed.
import os, struct, sys, time, zlib

DEV        = '/tmp/chrono_peer'
DROP_FIRST = '--drop-first' in sys.argv

def decode(b):
    if len(b) < 10 or b[:2] != b'CH' or b[2] != 1:
        return None
    typ  = b[3]
    seq  = struct.unpack('>I', b[4:8])[0]
    plen = struct.unpack('>H', b[8:10])[0]
    total = 10 + plen + 4
    if len(b) < total:
        return ('short', None, None, total)
    payload = b[10:10+plen]
    crc_rx  = struct.unpack('>I', b[10+plen:total])[0]
    if (zlib.crc32(b[:10+plen]) & 0xffffffff) != crc_rx:
        return ('badcrc', None, None, total)
    return (typ, seq, payload, total)

def encode(typ, seq, payload=b''):
    hdr = b'CH' + bytes([1, typ]) + struct.pack('>I', seq) + struct.pack('>H', len(payload))
    body = hdr + payload
    return body + struct.pack('>I', zlib.crc32(body) & 0xffffffff)

fd = os.open(DEV, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
print(f"peer ready on {DEV}"
      + (" [--drop-first]" if DROP_FIRST else ""), flush=True)

buf = b''
n = 0
try:
    while True:
        try:
            chunk = os.read(fd, 256)
            if chunk:
                buf += chunk
        except BlockingIOError:
            pass

        while True:
            r = decode(buf)
            if r is None:
                if buf:
                    buf = buf[1:]     # resync on bad magic/version
                break
            kind, seq, payload, total = r
            if kind == 'short':
                break
            if kind == 'badcrc':
                buf = buf[total:]
                continue
            buf = buf[total:]
            if kind == 1:             # COMMAND
                n += 1
                opcode = struct.unpack('<I', payload[:4])[0] if len(payload) >= 4 else 0
                if DROP_FIRST and n == 1:
                    print(f"peer: COMMAND #{n} seq={seq} opcode=0x{opcode:08x} -> DROPPED", flush=True)
                else:
                    print(f"peer: COMMAND #{n} seq={seq} opcode=0x{opcode:08x} -> ACK", flush=True)
                    os.write(fd, encode(2, seq))
            else:
                print(f"peer: unexpected type={kind} seq={seq}", flush=True)
        time.sleep(0.005)
except KeyboardInterrupt:
    print(f"\npeer: total {n} COMMANDs handled", flush=True)
