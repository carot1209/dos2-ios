"""Doc file dos2prof.bin cua ban v3.16: CPU ton vao dau khi tut FPS.
  python doc_prof.py dos2prof.bin [file chay cua game] [--cham 26] [--top 25] [--luong main]
"""
import argparse, bisect, collections, struct

THR = ["main", "GameThread", "ServerWorker thread", "WT_W_0", "WT_W_1"]
SEC = struct.Struct("<dffBBBx5Q5s3x")


def func_starts(path):
    """Dia chi dau cac ham (do lech tinh tu dau __TEXT), lay tu LC_FUNCTION_STARTS."""
    b = open(path, "rb").read()
    q, vm, r = 32, None, []
    for _ in range(struct.unpack_from("<I", b, 16)[0]):
        c, n = struct.unpack_from("<II", b, q)
        if c == 0x26:
            o, z = struct.unpack_from("<II", b, q + 8)
            a = s = v = 0
            for x in b[o:o + z]:
                v |= (x & 127) << s
                s += 7
                if x < 128:
                    if not v:
                        break
                    a += v
                    r.append(a)
                    v = s = 0
        q += n
    return r


def read(path):
    b = open(path, "rb").read()
    magic, ver, base, size = struct.unpack_from("<4sIQQ", b)
    assert magic == b"D2PF" and ver == 1, "khong phai file do CPU"
    o, secs, names = 24, [], {}
    while o + 4 <= len(b):
        t, a, n = struct.unpack_from("<BBH", b, o)
        o += 4
        if o + n > len(b):
            break                                       # game bi tat giua luc ghi
        if t == 83:
            v = SEC.unpack_from(b, o)
            secs.append(dict(zip(("at", "fps", "gpu", "heat", "kept", "cap", "instr", "cycles", "cpu", "runnable", "pageins"), v), pri=list(v[11]), s=[]))
        elif t == 78:
            names[struct.unpack_from("<I", b, o)[0]] = b[o + 4:o + n].decode("utf8", "replace")
        elif t == 84:
            ms, run, c = struct.unpack_from("<IBB", b, o)
            secs[-1]["s"].append((a, run, struct.unpack_from("<%dI" % c, b, o + 8)))
        o += n
    return secs, names


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("bin")
    ap.add_argument("exe", nargs="?")
    ap.add_argument("--cham", type=float, default=26)
    ap.add_argument("--top", type=int, default=25)
    ap.add_argument("--luong")
    a = ap.parse_args()
    secs, names = read(a.bin)
    fs = func_starts(a.exe) if a.exe else []

    def fn(x):
        if x == 0xFFFFFFFF:
            return "?"
        if x >> 31:
            return names.get(x & 0x7FFFFFFF, "?")
        i = bisect.bisect_right(fs, x) - 1
        return "0x%x" % (0x100000000 + (fs[i] if i >= 0 else x))

    # ---- tung giay: viec that va xung ----
    G = collections.defaultdict(list)
    for p, s in zip(secs, secs[1:]):
        dt, f = s["at"] - p["at"], s["fps"] * (s["at"] - p["at"])
        if s["fps"] <= 0 or not 0.3 < dt < 5:
            continue
        d = {k: s[k] - p[k] for k in ("instr", "cycles", "cpu", "runnable", "pageins")}
        G[("0.<16" if s["fps"] < 16 else "1.16-22" if s["fps"] < 22 else "2.22-26" if s["fps"] < 26 else "3.>=26", s["heat"])].append(
            (s["fps"], d["cycles"] / max(d["cpu"], 1), d["instr"] / f / 1e6, d["cpu"] / f / 1e6, d["runnable"] / f / 1e6, d["pageins"] / dt, (s["gpu"] - p["gpu"]) / dt * 100))
    print("FPS      nhiet  giay |  fps   GHz  tr.lenh/khung  ms CPU/khung  ms xep hang/khung  doc trang/s  GPU%")
    for k, v in sorted(G.items()):
        m = [sum(x) / len(v) for x in zip(*v)]
        print("%-8s %5d %5d | %4.1f %5.2f %14.1f %13.1f %18.1f %12.0f %5.0f" % ((k[0][2:], k[1], len(v)) + tuple(m)))
    if secs:
        print("uu tien luong:", dict(zip(THR, secs[-1]["pri"])))

    # ---- ham nao ----
    for ti, tn in enumerate(THR):
        if a.luong and a.luong != tn:
            continue
        for title, cond in (("TUT FPS (<%g)" % a.cham, lambda s: 0 < s["fps"] < a.cham), ("BINH THUONG", lambda s: s["fps"] >= a.cham)):
            S = [x for s in secs if cond(s) for x in s["s"] if x[0] == ti]
            if not S:
                continue
            run = [x for x in S if x[1]]
            print("\n== %s | %s: %d mau, dang chay %.0f%%" % (tn, title, len(S), 100 * len(run) / len(S)))
            for lab, T in (("chay", run), ("cho", [x for x in S if not x[1]])):
                own, inc = collections.Counter(), collections.Counter()
                for _, _, f in T:
                    # f[0] = pc, f[1] = lr (ham la chua luu lr thi day la ham goi; doi khi la dia chi cu), con lai la dia chi tro ve
                    c = [fn(f[0])] + [fn(x if x >> 31 else x - 1) for x in f[1:]]
                    g = next((y for y in c if y.startswith("0x")), "")
                    own[c[0] if c[0] == g else c[0] + " < " + g] += 1
                    inc.update(set(c))
                if len(T) * 20 < len(S):
                    continue
                print("  -- %s: %d mau; tinh ca ham con (trai) | rieng ham (phai), %% tren tong mau" % (lab, len(T)))
                for (x, n), y in zip(inc.most_common(a.top), own.most_common(a.top) + [("", 0)] * a.top):
                    print("  %5.1f %-52s | %5.1f %s" % (100 * n / len(S), x[:52], 100 * y[1] / len(S), y[0][:60]))


if __name__ == "__main__":
    main()
