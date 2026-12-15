#!/usr/bin/env python3
"""Local HTTP test server for OpenDM automated verification."""
import ctypes
import ctypes.wintypes as wt
import hashlib
import http.server
import os
import socketserver
import sys
import threading
import time

# --- Minimal Windows CNG BCrypt AES-128-CBC encryptor (zero external deps) ---
def aes128_cbc_encrypt(key: bytes, iv: bytes, plaintext: bytes) -> bytes:
    bcrypt = ctypes.windll.bcrypt
    BCRYPT_ALG_HANDLE = ctypes.c_void_p
    BCRYPT_KEY_HANDLE = ctypes.c_void_p
    hAlg = BCRYPT_ALG_HANDLE()
    hKey = BCRYPT_KEY_HANDLE()

    if bcrypt.BCryptOpenAlgorithmProvider(ctypes.byref(hAlg), "AES", None, 0) != 0:
        raise RuntimeError("BCryptOpenAlgorithmProvider failed")
    try:
        cbc = ctypes.create_unicode_buffer("ChainingModeCBC")
        if bcrypt.BCryptSetProperty(hAlg, "ChainingMode", cbc, ctypes.sizeof(cbc), 0) != 0:
            raise RuntimeError("BCryptSetProperty failed")
        obj_len = wt.DWORD()
        cb = wt.DWORD()
        bcrypt.BCryptGetProperty(hAlg, "ObjectLength", ctypes.byref(obj_len), 4, ctypes.byref(cb), 0)
        key_obj = (ctypes.c_ubyte * obj_len.value)()
        key_buf = (ctypes.c_ubyte * len(key)).from_buffer_copy(key)
        if bcrypt.BCryptGenerateSymmetricKey(hAlg, ctypes.byref(hKey), key_obj, obj_len.value, key_buf, len(key), 0) != 0:
            raise RuntimeError("BCryptGenerateSymmetricKey failed")
        try:
            iv_buf = (ctypes.c_ubyte * 16).from_buffer_copy(iv)
            pt_buf = (ctypes.c_ubyte * len(plaintext)).from_buffer_copy(plaintext)
            out_cap = len(plaintext) + 16
            out_buf = (ctypes.c_ubyte * out_cap)()
            out_len = wt.DWORD()
            # BCRYPT_BLOCK_PADDING = 1
            st = bcrypt.BCryptEncrypt(hKey, pt_buf, len(plaintext), None, iv_buf, 16, out_buf, out_cap, ctypes.byref(out_len), 1)
            if st != 0:
                raise RuntimeError(f"BCryptEncrypt failed: {st}")
            return bytes(out_buf[: out_len.value])
        finally:
            bcrypt.BCryptDestroyKey(hKey)
    finally:
        bcrypt.BCryptCloseAlgorithmProvider(hAlg, 0)


def make_pattern_bytes(size: int, seed: int) -> bytes:
    # Fast deterministic pseudo-random block pattern
    out = bytearray()
    block_idx = 0
    while len(out) < size:
        h = hashlib.sha256(f"{seed}:{block_idx}".encode("ascii")).digest()
        out.extend(h * 64)  # 2048 bytes per iteration
        block_idx += 1
    return bytes(out[:size])


MULTI_DATA = make_pattern_bytes(4 * 1024 * 1024, 101)
SLOW_DATA = make_pattern_bytes(2 * 1024 * 1024, 202)
NORANGE_DATA = make_pattern_bytes(512 * 1024, 303)

HLS_KEY = bytes(range(16))
HLS_IV = bytes.fromhex("000102030405060708090a0b0c0d0e0f")
HLS_SEG_PLAIN = [make_pattern_bytes(64 * 1024, 400 + i) for i in range(4)]
HLS_SEG_ENC = [aes128_cbc_encrypt(HLS_KEY, HLS_IV, s) for s in HLS_SEG_PLAIN]
HLS_FULL_PLAIN = b"".join(HLS_SEG_PLAIN)


class TestHandler(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, format, *args):
        pass

    def _send_ranged(self, data: bytes, etag: str, filename: str, send_body: bool, pace_ms: float = 0.0):
        total = len(data)
        range_hdr = self.headers.get("Range")
        if range_hdr and range_hdr.startswith("bytes="):
            spec = range_hdr[6:].split(",")[0].strip()
            parts = spec.split("-")
            start = int(parts[0]) if parts[0] else 0
            end = int(parts[1]) if len(parts) > 1 and parts[1] else total - 1
            if start >= total or start > end:
                self.send_response(416)
                self.send_header("Content-Range", f"bytes */{total}")
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            end = min(end, total - 1)
            chunk = data[start : end + 1]
            self.send_response(206)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Accept-Ranges", "bytes")
            self.send_header("ETag", etag)
            self.send_header("Content-Disposition", f'attachment; filename="{filename}"')
            self.send_header("Content-Range", f"bytes {start}-{end}/{total}")
            self.send_header("Content-Length", str(len(chunk)))
            self.end_headers()
            if send_body:
                self._write_chunks(chunk, pace_ms)
            return

        self.send_response(200)
        self.send_header("Content-Type", "application/octet-stream")
        self.send_header("Accept-Ranges", "bytes")
        self.send_header("ETag", etag)
        self.send_header("Content-Disposition", f'attachment; filename="{filename}"')
        self.send_header("Content-Length", str(total))
        self.end_headers()
        if send_body:
            self._write_chunks(data, pace_ms)

    def _write_chunks(self, payload: bytes, pace_ms: float):
        pos = 0
        blk = 32768
        while pos < len(payload):
            try:
                self.wfile.write(payload[pos : pos + blk])
                self.wfile.flush()
            except OSError:
                break
            pos += blk
            if pace_ms > 0:
                time.sleep(pace_ms / 1000.0)

    def do_HEAD(self):
        self._handle(send_body=False)

    def do_GET(self):
        self._handle(send_body=True)

    def _handle(self, send_body: bool):
        p = self.path.split("?")[0]
        if p == "/files/multi.bin":
            self._send_ranged(MULTI_DATA, '"etag-multi-1"', "custom_multi.bin", send_body, 0.0)
        elif p == "/files/slow.bin":
            self._send_ranged(SLOW_DATA, '"etag-slow-1"', "slow_resume.bin", send_body, 3.0)
        elif p == "/files/no_range.bin":
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(NORANGE_DATA)))
            self.end_headers()
            if send_body:
                self._write_chunks(NORANGE_DATA, 0.0)
        elif p == "/chunked":
            self.send_response(200)
            self.send_header("Content-Type", "image/jpeg")
            self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Connection", "close")
            self.end_headers()
            if send_body:
                pos = 0
                blk = 16384
                while pos < len(NORANGE_DATA):
                    part = NORANGE_DATA[pos : pos + blk]
                    self.wfile.write(f"{len(part):x}\r\n".encode("ascii"))
                    self.wfile.write(part)
                    self.wfile.write(b"\r\n")
                    pos += len(part)
                self.wfile.write(b"0\r\n\r\n")
                self.wfile.flush()
            self.close_connection = True
        elif p == "/hls/master.m3u8":
            body = (
                "#EXTM3U\n"
                "#EXT-X-STREAM-INF:BANDWIDTH=500000,RESOLUTION=640x360\n"
                "/hls/low.m3u8\n"
                "#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1920x1080\n"
                "/hls/high.m3u8\n"
            ).encode("utf-8")
            self._send_text(body, "application/vnd.apple.mpegurl", send_body)
        elif p == "/hls/high.m3u8":
            body = (
                "#EXTM3U\n"
                "#EXT-X-TARGETDURATION:4\n"
                "#EXT-X-MEDIA-SEQUENCE:0\n"
                '#EXT-X-KEY:METHOD=AES-128,URI="/hls/key.bin",IV=0x000102030405060708090a0b0c0d0e0f\n'
                "#EXTINF:4.0,\n/hls/seg0.ts\n"
                "#EXTINF:4.0,\n/hls/seg1.ts\n"
                "#EXTINF:4.0,\n/hls/seg2.ts\n"
                "#EXTINF:4.0,\n/hls/seg3.ts\n"
                "#EXT-X-ENDLIST\n"
            ).encode("utf-8")
            self._send_text(body, "application/vnd.apple.mpegurl", send_body)
        elif p == "/hls/key.bin":
            self._send_text(HLS_KEY, "application/octet-stream", send_body)
        elif p.startswith("/hls/seg") and p.endswith(".ts"):
            idx = int(p[8:-3])
            self._send_text(HLS_SEG_ENC[idx], "video/mp2t", send_body)
        elif p == "/site/index.html":
            html = (
                "<html><body>"
                '<img src="/site/pic.png">'
                '<a href="page2.html">Next</a>'
                '<a href="https://external.invalid/ext.zip">External</a>'
                "</body></html>"
            ).encode("utf-8")
            self._send_text(html, "text/html", send_body)
        elif p == "/site/page2.html":
            html = (
                "<html><body>"
                '<a href="/site/doc.pdf">Manual</a>'
                '<a href="/site/archive.zip">Bundle</a>'
                "</body></html>"
            ).encode("utf-8")
            self._send_text(html, "text/html", send_body)
        else:
            self.send_response(404)
            self.send_header("Content-Length", "0")
            self.end_headers()

    def _send_text(self, body: bytes, ct: str, send_body: bool):
        self.send_response(200)
        self.send_header("Content-Type", ct)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if send_body:
            self.wfile.write(body)


class ThreadedHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True


def main():
    srv = ThreadedHTTPServer(("127.0.0.1", 0), TestHandler)
    port = srv.server_address[1]
    h_multi = hashlib.sha256(MULTI_DATA).hexdigest()
    h_slow = hashlib.sha256(SLOW_DATA).hexdigest()
    h_norange = hashlib.sha256(NORANGE_DATA).hexdigest()
    h_hls = hashlib.sha256(HLS_FULL_PLAIN).hexdigest()
    print(f"READY {port} {h_multi} {h_slow} {h_norange} {h_hls}", flush=True)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass


if __name__ == "__main__":
    main()
