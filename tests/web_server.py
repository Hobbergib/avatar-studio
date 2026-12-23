#!/usr/bin/env python3
"""A web server that behaves well, badly, slowly or dishonestly, as asked.

    web_server.py folder    makes certificates in the folder, prints its ports
"""
import os
import socket
import ssl
import subprocess
import sys
import threading
import time

folder = sys.argv[1]


def openssl(*words, text=""):
    subprocess.run(["openssl", *words], cwd=folder, input=text.encode(), check=True, capture_output=True)


def make_certificates():
    openssl("ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", "root.key")
    openssl("req", "-x509", "-new", "-key", "root.key", "-subj", "/CN=Test root", "-days", "3650", "-out", "root.pem",
            "-addext", "keyUsage=critical,keyCertSign")
    openssl("x509", "-in", "root.pem", "-outform", "DER", "-out", "root.der")
    names = ",".join("DNS:%s.test" % n for n in ("good", "other", "old", "new", "expired"))
    for name, bits in (("good", ["genrsa", "-out", "good.key", "2048"]), ("self", ["ecparam", "-name", "prime256v1", "-genkey", "-noout", "-out", "self.key"])):
        openssl(*bits)
    openssl("req", "-new", "-key", "good.key", "-subj", "/CN=good.test", "-out", "good.csr")
    with open(os.path.join(folder, "names"), "w") as f:
        f.write("subjectAltName=" + names + "\n")
    openssl("x509", "-req", "-in", "good.csr", "-CA", "root.pem", "-CAkey", "root.key", "-CAcreateserial", "-days", "365", "-extfile", "names", "-out", "good.pem")
    openssl("req", "-x509", "-new", "-key", "self.key", "-subj", "/CN=self.test", "-days", "365", "-out", "self.pem", "-addext", "subjectAltName=DNS:self.test")


def context(name, low=None, high=None):
    c = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    c.load_cert_chain(os.path.join(folder, name + ".pem"), os.path.join(folder, name + ".key"))
    if low:
        c.minimum_version = low
    if high:
        c.maximum_version = high
    return c


make_certificates()
main = context("good")
others = {"self.test": context("self")}


def choose(connection, name, _):
    connection.context = others.get(name, main)


main.sni_callback = choose
lock = threading.Lock()
state = {"connections": 0, "drops": 0, "asked": 0}


def pattern(n):
    return bytes(i * 7 % 251 for i in range(251)) * (n // 251) + bytes(i * 7 % 251 for i in range(n % 251))


def serve(raw, number, way):
    try:
        s = way.wrap_socket(raw, server_side=True)
    except (OSError, ssl.SSLError):
        raw.close()
        return
    s.settimeout(20)
    data = b""

    def answer(body, status="200 OK", extra=""):
        s.sendall(("HTTP/1.1 %s\r\nContent-Length: %d\r\n%s\r\n" % (status, len(body), extra)).encode() + body)

    try:
        while True:
            while b"\r\n\r\n" not in data:
                more = s.recv(4096)
                if not more:
                    return
                data += more
            head, data = data.split(b"\r\n\r\n", 1)
            with lock:
                state["asked"] += 1
            path = head.split(b" ")[1].decode("latin1")
            if path == "/hello":
                answer(b"hello")
            elif path == "/head":
                answer(head)
            elif path == "/version":
                answer(s.version().encode())
            elif path == "/connection":
                answer(b"%d" % number)
            elif path == "/hangup":  # says nothing about it
                answer(b"%d" % number)
                return
            elif path == "/close":
                answer(b"%d" % number, extra="Connection: close\r\n")
                return
            elif path == "/early":
                s.sendall(b"HTTP/1.1 103 Early Hints\r\nLink: </x>\r\n\r\n")
                answer(b"after hints")
            elif path in ("/chunked", "/chunked-long"):
                s.sendall(b"HTTP/1.1 200 OK\r\ntransfer-encoding:  Chunked\r\n\r\n")
                body, at, size = pattern(300000 if path == "/chunked" else 3000000), 0, 1
                while at < len(body):
                    part = body[at:at + size]
                    s.sendall(b"%x;note=1\r\n" % len(part) + part + b"\r\n")
                    at += size
                    size = size * 3 % 20011 + 1
                s.sendall(b"0\r\nTrailer: x\r\n\r\n")
            elif path == "/big":
                answer(pattern(3000000))
            elif path == "/until-the-end":
                s.sendall(b"HTTP/1.1 200 OK\r\n\r\n" + pattern(50000))
                s.unwrap().close()
                return
            elif path == "/redirect":
                answer(b"", "302 Found", "Location: /hello\r\n")
            elif path == "/away":
                answer(b"moved", "301 Moved", "location: https://other.test/head\r\n")
            elif path == "/sideways/a":
                answer(b"", "307 Moved", "Location: b?c=1\r\n")
            elif path == "/loop":
                answer(b"", "302 Found", "Location: /loop\r\n")
            elif path == "/missing":
                answer(b"nothing here", "404 Not Found")
            elif path == "/slow":
                s.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 1000\r\n\r\n")
                for _ in range(1000):
                    s.sendall(b"x")
                    time.sleep(0.02)
            elif path == "/silent":
                time.sleep(10)
                return
            elif path == "/drop" or path == "/drop-once":
                with lock:
                    state["drops"] += 1
                    fine = path == "/drop-once" and state["drops"] > 1
                if fine:
                    answer(b"second time")
                    continue
                s.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 5000\r\n\r\n" + b"y" * 1000)
                s.shutdown(socket.SHUT_RDWR)
                return
            elif path == "/nonsense":
                s.sendall(b"SSH-2.0-hello\r\n\r\n")
                return
            elif path == "/flood":
                s.sendall(b"HTTP/1.1 200 OK\r\n")
                for i in range(4000):
                    s.sendall(b"X-%d: " % i + b"z" * 100 + b"\r\n")
                return
            elif path == "/bad-chunk":
                s.sendall(b"HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nfffffffffffffffff\r\nabc\r\n")
                return
            elif path == "/bad-length":
                s.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 99999999999999999999\r\n\r\nabc")
                return
            elif path == "/asked":
                answer(b"%d" % state["asked"])
            else:
                answer(b"?", "404 Not Found")
    except (OSError, ssl.SSLError, ValueError):
        pass
    finally:
        try:
            s.close()
        except OSError:
            pass


def listen(listener, way):
    while True:
        connection, _ = listener.accept()
        with lock:
            state["connections"] += 1
            number = state["connections"]
        threading.Thread(target=serve, args=(connection, number, way), daemon=True).start()


doors = [socket.create_server(("127.0.0.1", 0), backlog=50) for _ in range(4)]  # the last takes calls, but never speaks
print(*(d.getsockname()[1] for d in doors), flush=True)
for door, way in zip(doors, (main, context("good", high=ssl.TLSVersion.TLSv1_2), context("good", low=ssl.TLSVersion.TLSv1_3))):
    threading.Thread(target=listen, args=(door, way), daemon=True).start()
while True:
    time.sleep(10)
