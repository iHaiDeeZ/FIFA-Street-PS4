#!/usr/bin/env python3
"""Copies the extracted disc to /data/FIFAStreet/game on the console over FTP, for the program-only package.

Each file is read back and its SHA-256 compared; files the console already has with the right size are only checked.
$SystemUpdate and nxeart are left out: the game does not use them.
Usage: upload_game.py DISC_FOLDER CONSOLE_IP [PORT, default 2121]
"""
import ftplib
import hashlib
import os
import queue
import sys
import threading
import time

disc, ip = sys.argv[1:3]
port = int(sys.argv[3]) if len(sys.argv) > 3 else 2121
ROOT = "/data/FIFAStreet/game"
BLOCK = 1 << 20
files = []
for folder, dirs, names in os.walk(disc):
    dirs[:] = [d for d in dirs if d != "$SystemUpdate"]
    for name in names:
        path = os.path.join(folder, name)
        rel = os.path.relpath(path, disc).replace(os.sep, "/")
        if rel != "nxeart":
            files.append((os.path.getsize(path), rel, path))
files.sort(reverse=True)
total = sum(f[0] for f in files)
print(f"{len(files)} files, {total / 1e9:.2f} GB", flush=True)


def connect():
    ftp = ftplib.FTP(timeout=60)
    ftp.connect(ip, port)
    ftp.login()
    ftp.voidcmd("TYPE I")
    return ftp


ftp = connect()
folders = {ROOT}
for _, rel, _ in files:
    parent = os.path.dirname(rel)
    while parent:
        folders.add(f"{ROOT}/{parent}")
        parent = os.path.dirname(parent)
for folder in sorted(folders, key=len):
    try:
        ftp.mkd(folder)
    except ftplib.error_perm:
        pass
ftp.quit()

work = queue.Queue()
for f in files:
    work.put(f)
failed, lock, done, start = [], threading.Lock(), [0], time.time()


def one(ftp, size, rel, path):
    local = hashlib.sha256()
    try:
        have = ftp.size(f"{ROOT}/{rel}")
    except ftplib.error_perm:
        have = None
    with open(path, "rb") as f:
        if have == size:
            while block := f.read(BLOCK):
                local.update(block)
        else:
            ftp.storbinary(f"STOR {ROOT}/{rel}", f, BLOCK, lambda b: local.update(b))
    remote = hashlib.sha256()
    ftp.retrbinary(f"RETR {ROOT}/{rel}", remote.update, BLOCK)
    return local.digest() == remote.digest()


def run():
    ftp = connect()
    while True:
        try:
            size, rel, path = work.get_nowait()
        except queue.Empty:
            return
        ok, note = False, ""
        for _ in range(3):
            try:
                ok = one(ftp, size, rel, path)
                if ok:
                    break
                note = "read back differently"
                ftp.delete(f"{ROOT}/{rel}")
            except (OSError, EOFError, ftplib.Error) as e:
                note = str(e)
                time.sleep(3)
                try:
                    ftp = connect()
                except OSError:
                    pass
        with lock:
            done[0] += size
            if not ok:
                failed.append(rel)
            if size > 50_000_000 or not ok or work.empty():
                print(f"{done[0] / total * 100:5.1f}% {time.time() - start:5.0f} s  {rel}  {'ok' if ok else 'FAILED ' + note}", flush=True)


threads = [threading.Thread(target=run) for _ in range(2)]
for t in threads:
    t.start()
for t in threads:
    t.join()
print(f"{len(files) - len(failed)} of {len(files)} files on the console, read back identical")
sys.exit(1 if failed else 0)
