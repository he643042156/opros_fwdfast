#!/usr/bin/env python3
"""Extract every FIT image with dumpimage and prove size+sha256 identity.

Usage: fit_member_proof.py <itb> <outdir> <k.sha> <d.sha> <r.sha>
Writes <outdir>/fit_member_proof.json and prints it.
"""
import hashlib
import json
import os
import subprocess
import sys

EXPECTED = [("kernel", 0), ("fdt", 1), ("ramdisk", 2)]


def sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def main():
    itb, outdir = sys.argv[1], sys.argv[2]
    exp = [sys.argv[3], sys.argv[4], sys.argv[5]]
    os.makedirs(outdir, exist_ok=True)
    proof = {"fit": itb, "fit_sha256": sha(itb),
             "fit_size": os.stat(itb).st_size, "members": {}, "errors": []}
    for (name, idx), want in zip(EXPECTED, exp):
        out = os.path.join(outdir, "%s.bin" % name)
        r = subprocess.run(["dumpimage", "-T", "flat_dt", "-p", str(idx),
                            "-o", out, itb],
                           capture_output=True, text=True)
        if r.returncode != 0:
            proof["errors"].append("dumpimage %s failed: %s" %
                                   (name, (r.stderr or r.stdout).strip()))
            continue
        got = sha(out)
        entry = {"index": idx, "size": os.stat(out).st_size,
                 "sha256": got, "expected_sha256": want,
                 "match": got == want}
        if not entry["match"]:
            proof["errors"].append("sha mismatch: %s" % name)
        proof["members"][name] = entry
    proof["verdict"] = "PASS" if not proof["errors"] else "FAIL"
    text = json.dumps(proof, indent=2, sort_keys=True)
    open(os.path.join(outdir, "fit_member_proof.json"), "w").write(text + "\n")
    print(text)
    return 0 if not proof["errors"] else 1


if __name__ == "__main__":
    sys.exit(main())
