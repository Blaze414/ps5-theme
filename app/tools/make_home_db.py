#!/usr/bin/env python3
"""Writes tests/home.db and tests/home.txt for tests/core_check.cpp: the app database the plugin's host tests read
(ps5-theme tests/host/test_e2e.py homerows_db: small pages so the icon table takes several levels, a record longer than
a page, every value type, the console's dispLocation values) and the rows the web manager's reader gives for it."""
import os, re, sqlite3, sys

here = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tests")
path = os.path.join(here, "home.db")
if os.path.exists(path):
    os.remove(path)
db = sqlite3.connect(path)
db.execute("PRAGMA page_size=1024")
db.execute("CREATE TABLE tbl_appinfo (titleId TEXT, key TEXT, val TEXT)")
db.execute('CREATE TABLE tbl_iconinfo_1234567890 ("titleId" TEXT NOT NULL, titleName TEXT, lastAccessIndex INTEGER, '
           "dispLocation INTEGER, visible INTEGER, pinnedStatus INTEGER, score REAL, icon BLOB, PRIMARY KEY(titleId))")
rows = [("NPXS40047", "PlayStation Store", 6, 146, 1, 2), ("NPXS40071", "Game Library", 8, 146, 1, 2),
        ("NPXS40063", "Welcome", 0, 147, 0, 2), ("NPXS40056", "All Apps", 7, 148, 1, 2), ("NPXS40139", "App Library", 10, 148, 1, 2),
        ("NPXS40075", "Media Gallery", 25, 154, 1, None), ("NPXS40053", "Discover", 0, 1, 0, 2),
        ("PPSA26344", "Ghost of Yōtei", 18, 138, 1, None), ("PPSA01650", "YouTube", 181, 188, 1, None),
        ("PPSA99999", "Hidden Game", 999, 138, 0, None), ("bad id", "Not a title", 500, 138, 1, None)]
rows += [(f"PPSA{10000 + i:05d}", f"Game {i}", 100 + i, 138, 1, None) for i in range(14)]
rows += [(f"APPS{20000 + i:05d}", f"App {i}", 300 - i, 188, 1, None) for i in range(3)]
for i, r in enumerate(rows):
    blob = bytes((i * 7 + k) % 256 for k in range(3000 if i == 3 else 40))
    db.execute("INSERT INTO tbl_iconinfo_1234567890 VALUES (?,?,?,?,?,?,?,?)", (*r, -1.5 * i, blob))
db.executemany("INSERT INTO tbl_appinfo VALUES (?,?,?)", [(f"PPSA{i:05d}", "k", "v" * 200) for i in range(200)])
db.commit()
got = list(db.execute("SELECT titleId, length(icon), score FROM tbl_iconinfo_1234567890 ORDER BY titleId"))
db.close()
games = sorted((r for r in rows if r[3] in (138, 154) and r[4] and re.fullmatch(r"[A-Z]{4}\d{5}", r[0])), key=lambda r: -r[2])[:12]
media = sorted((r for r in rows if r[3] == 188 and r[4]), key=lambda r: -r[2])[:12]
with open(os.path.join(here, "home.txt"), "w") as f:
    f.write("columns titleId,titleName,lastAccessIndex,dispLocation,visible,pinnedStatus,score,icon\n")
    f.write(f"rows {len(got)}\n")
    f.write("games " + ",".join(["NPXS40047", *[r[0] for r in games], "NPXS40071"]) + "\n")
    f.write("media " + ",".join(["NPXS40056", *[r[0] for r in media], "NPXS40139"]) + "\n")
    for t, n, s in got:
        if " " not in t:   # ("bad id": not a title, read but never shown)
            f.write(f"row {t} {n} {s}\n")
print("wrote", path, os.path.getsize(path), "bytes")
