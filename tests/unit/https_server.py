"""GitHub's part in test_https.c: a TLS server on localhost that sends each path's answer byte for byte, then closes."""
import os, socket, ssl, subprocess, sys, threading, time
port, pem = int(sys.argv[1]), sys.argv[2]
subprocess.run(["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes", "-days", "2", "-subj", "/CN=localhost", "-addext",
                "subjectAltName=DNS:" + (sys.argv[3] if len(sys.argv) > 3 else "localhost"), "-keyout", pem + ".key", "-out", pem], check=True, capture_output=True)
H = b"HTTP/1.1 200 OK\r\n"
def ok(n, more=b""): return H + b"Content-Length: %d\r\n" % n + more + b"\r\n"
def chunks(*c): return H + b"Transfer-Encoding: chunked\r\n\r\n" + b"".join(c)
def to(where, code=302): return b"HTTP/1.1 %d Moved\r\nLocation: %s\r\n\r\n" % (code, where)
BIG = bytes(range(256)) * 400
ANSWERS = {
    "/hello": ok(5) + b"hello", "/empty": ok(0), "/big": ok(len(BIG)) + BIG, "/lf": b"HTTP/1.1 200 OK\nContent-Length: 2\n\nhi",
    "/close": H + b"\r\nuntil the end", "/more": ok(5) + b"hello and more", "/short": ok(50) + b"hello", "/continue": b"HTTP/1.1 100 Continue\r\nContent-Length: 9\r\n\r\n" + ok(2) + b"hi",
    "/len-minus": H + b"Content-Length: -5\r\n\r\nhello", "/len-word": H + b"Content-Length: five\r\n\r\nhello", "/len-huge": H + b"Content-Length: 99999999999999999999999\r\n\r\n", "/len-over": ok(200001),
    "/chunked": chunks(b"5\r\nhello\r\n", b"6;x=y\r\n world\r\n", b"0\r\nTrailer: x\r\n\r\n"), "/chunk-big": chunks(b"%x\r\n" % len(BIG) + BIG + b"\r\n", b"0\r\n\r\n"),
    "/chunk-none": chunks(b"0\r\n\r\n"), "/chunk-word": chunks(b"zz\r\n"), "/chunk-minus": chunks(b"-5\r\nhello\r\n"), "/chunk-huge": chunks(b"ffffffffffffffffffff\r\n"), "/chunk-most": chunks(b"ffffffffffffffff\r\n"),
    "/chunk-tail": chunks(b"5\r\nhelloXX\r\n0\r\n\r\n"), "/chunk-cut": chunks(b"5\r\nhel"), "/chunk-noend": chunks(b"5\r\nhello\r\n"), "/chunk-trail": chunks(b"0\r\n" + b"a: b\r\n" * 200),
    "/nohttp": b"SSH-2.0-x\r\n\r\n", "/status": b"HTTP/1.1 2x0 OK\r\n\r\n", "/nothing": b"", "/half": b"HTTP/1.1 200 OK\r\nConte", "/headers": H + b"a: b\r\n" * 300 + b"\r\n", "/line": H + b"a: " + b"b" * 20000 + b"\r\n\r\n",
    "/404": b"HTTP/1.1 404 Not Found\r\nContent-Length: 2\r\n\r\nno", "/500": b"HTTP/1.1 500 Oh\r\n\r\n", "/204": b"HTTP/1.1 204 None\r\n\r\n",
    "/to-hello": to(b"/hello"), "/to-full": to(b"https://localhost:%d/hello" % port, 307), "/to-loop": to(b"/to-loop"), "/to-http": to(b"http://localhost/hello"), "/to-evil": to(b"https://evil.example/hello"), "/to-slashes": to(b"//evil.example/x"),
    "/to-none": b"HTTP/1.1 302 Moved\r\n\r\n", "/to-space": to(b"/a b"), "/to-long": to(b"/" + b"a" * 5000), "/to-word": to(b"hello"),
}
for i in range(6): ANSWERS["/hop%d" % i] = to(b"/hop%d" % (i - 1)) if i else ANSWERS["/hello"]
ANSWERS["/hop6"] = to(b"/hop5")
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); ctx.load_cert_chain(pem, pem + ".key")
def serve(s):
    try:
        with ctx.wrap_socket(s, server_side=True) as t:
            got = b""
            while b"\r\n\r\n" not in got: got += t.recv(4096) or b"\r\n\r\n"
            path = got.split()[1].decode()
            if path == "/drip":
                for b in ok(5) + b"hello": t.sendall(bytes([b])); time.sleep(0.001)
            elif path == "/garbage":      # a record that doesn't decrypt, in the middle of an answer
                t.sendall(ok(500) + b"hello"); time.sleep(0.05); socket.socket(fileno=os.dup(t.fileno())).sendall(b"\x17\x03\x03\x00\x20" + b"x" * 32); time.sleep(0.2); return
            elif path == "/file": t.sendall(ok(os.path.getsize("/tmp/unit-file")) + open("/tmp/unit-file", "rb").read())
            elif path == "/request": t.sendall(ok(len(got)) + got)
            else: t.sendall(ANSWERS[path])
            t.unwrap()
    except (OSError, KeyError): pass
def plain(l):      # port + 10: no TLS at all
    while True:
        s = l.accept()[0]; s.recv(4096); s.sendall(b"HTTP/1.1 400 Bad Request\r\n\r\n"); s.close()
threading.Thread(target=plain, args=(socket.create_server(("127.0.0.1", port + 10)),), daemon=True).start()
l = socket.create_server(("127.0.0.1", port), backlog=50); print("ready", flush=True)
while True: threading.Thread(target=serve, args=(l.accept()[0],), daemon=True).start()
