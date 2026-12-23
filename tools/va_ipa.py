#!/usr/bin/env python3
"""Va file chay DOS2 iOS 3.6.72, cap nhat menu Cai dat, dat dylib moi va dong IPA nho.

  python va_ipa.py                     va file chay + Root.plist (chua dong IPA)
  python va_ipa.py --dylib X.dylib     them: chep dylib va dong DOS2_iPhone_v3.21.ipa

Chay lai nhieu lan khong sao. File goc duoc luu canh Payload voi duoi .truoc_v3.21.
"""
import argparse, os, plistlib, shutil, struct, sys, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.normpath(os.path.join(HERE, "..", "..", "builds", "dos2-3.6.72"))
APPREL = "Payload/Divinity Original Sin 2.app"
EXE = "Divinity Original Sin 2"
VERSION = "v3.21"
NOP = 0xD503201F
TEXT_VM = 0x100000000

# (dia chi, lenh goc, lenh moi, ghi chu)
PATCHES = [
    # Engine ghi de cau hinh theo bac RAM sau khi doc xong -> bo cac lenh ghi, dylib se ghi gia tri nguoi dung chon
    (0x1004CFA1C, 0xB900351F, NOP, "TextureDetail (RAM cao)"),
    (0x1004CFA38, 0xB900350B, NOP, "TextureDetail (RAM vua)"),
    (0x1004CFA48, 0xB9003509, NOP, "TextureDetail (RAM thap)"),
    (0x1004CFA5C, 0xB9004909, NOP, "LightingDetail"),
    (0x1004CFA60, 0xB900510B, NOP, "ShadowQuality"),
    (0x1004CFA68, 0xB9003909, NOP, "TextureFiltering"),
    (0x1004CFA74, 0xB9004109, NOP, "ModelDetail"),
    (0x1004CFA78, 0x39019509, NOP, "SSAOEnabled"),
    (0x1004CFA7C, 0x39013909, NOP, "PointLightShadowsEnabled"),
    (0x1004CFA80, 0x39018109, NOP, "BloomEnabled"),
    (0x1004CFA88, 0xB9005D0A, NOP, "AntiAliasing"),
    # Khi mo bang giao dien, engine ve o muc khoaFPS/2. Khoa 20 se thanh 10 -> dat san 15 (khoa 30 van la 15 nhu goc)
    (0x10174D01C, 0x350000A8, 0x32000D08, "FPS khi mo bang: orr w8, w8, #15"),
    (0x10174D020, 0xAA0903E8, 0x14000004, "FPS khi mo bang: b 0x10174d030"),
]


def patch_exe(path, backup):
    b = bytearray(open(path, "rb").read())
    if struct.unpack_from("<I", b)[0] != 0xFEEDFACF:
        sys.exit("LOI: khong phai Mach-O arm64: " + path)
    todo = []
    for va, old, new, name in PATCHES:
        cur = struct.unpack_from("<I", b, va - TEXT_VM)[0]
        if cur == new:
            continue
        if cur != old:
            sys.exit("LOI: lenh tai %#x la %08x, cho doi %08x (%s). Khong ghi gi." % (va, cur, old, name))
        todo.append((va, new))
    if not todo:
        print("File chay: da va tu truoc")
        return
    if not os.path.exists(backup):
        shutil.copy2(path, backup)
    for va, new in todo:
        struct.pack_into("<I", b, va - TEXT_VM, new)
    tmp = path + ".part"
    open(tmp, "wb").write(b)
    os.replace(tmp, path)
    print("File chay: da va %d lenh (goc luu tai %s)" % (len(todo), os.path.basename(backup)))


def multi(key, title, titles, values):
    return {"Type": "PSMultiValueSpecifier", "Key": key, "Title": title, "DefaultValue": 0, "Titles": titles, "Values": values}


def toggle(key, title, default):
    return {"Type": "PSToggleSwitchSpecifier", "Key": key, "Title": title, "DefaultValue": default}


def level(key, title, labels):
    return multi(key, title, ["Mac dinh"] + labels, list(range(len(labels) + 1)))


NEW = {
    "gfx_fps": multi("gfx_fps", "Khoa FPS", ["Mac dinh (30)", "20", "30", "60 (rat nong may)"], [0, 20, 30, 60]),
    "gfx_thermal_cap": toggle("gfx_thermal_cap", "Tu dong ha xuong 20 FPS khi nong may", True),
    "gfx_server_fps": multi("gfx_server_fps", "Nhip AI va luat choi (giam CPU)", ["Mac dinh (30)", "25", "20", "15"], [0, 25, 20, 15]),
    "gfx_bench": toggle("gfx_bench", "Do chi phi hieu ung (dung yen 2 phut)", False),
    "gfx_scale": multi("gfx_scale", "Do phan giai", ["Mac dinh", "100%", "75%", "67%", "60%", "50%", "40%", "33%"], [0, 100, 75, 67, 60, 50, 40, 33]),
    "gfx_shadowq": level("gfx_shadowq", "Chat luong bong do", ["0 (dep nhat)", "1", "2 (nhe nhat)"]),
    "gfx_texture": level("gfx_texture", "Chat luong texture", ["0 (net nhat)", "1", "2", "3 (nhe nhat)"]),
    "gfx_lighting": level("gfx_lighting", "Chat luong anh sang", ["0 (dep nhat)", "1", "2 (nhe nhat)"]),
    "gfx_model": level("gfx_model", "Chat luong model", ["0", "1", "2"]),
    "gfx_filter": level("gfx_filter", "Loc texture", ["0", "1", "2", "3", "4", "5", "6"]),
    # Dylib van mac dinh BAT muc nay; menu cu hien TAT nen sai
    "odr_auto_empty": toggle("odr_auto_empty", "Tao tag rong neu thieu", True),
}


# Chu hien trong Cai dat (v3.21: tieng Viet co dau). Khoa va gia tri giu nguyen nen cai dat cu cua nguoi dung khong mat.
GROUPS = [
    ("Bản vá DOS2 cho iPhone", "Đo RAM chi tiết: ghi vào log xem phần nào của game chiếm RAM. Chỉ bật khi cần dò, có tác dụng sau khi mở lại game."),
    ("Đồ họa và hiệu năng", "Phần lớn mục ở đây cần mở lại game. Riêng Đo độ nặng hiệu ứng: vào màn chơi rồi mới bật, quay lại game và đứng yên khoảng 2 phút. Game tự bật tắt từng hiệu ứng, ghi kết quả vào log rồi trả lại như cũ."),
    ("Hiệu ứng (từng mục)", "Mặc định: theo game, hoặc theo Cấu hình iPhone 11 Pro Max nếu mục đó đang bật. Các mục Bật/Tắt đổi ngay khi quay lại game (trừ Vải); các mục đánh số cần mở lại game."),
]
MD, BT = "Mặc định", ["Mặc định", "Bật", "Tắt"]
TEXT = {
    "odr_bypass": "Đọc dữ liệu từ Documents", "fake_free_space": "Báo còn nhiều dung lượng trống", "odr_log": "Ghi log (dos2odr.log)",
    "odr_log_files": "Log từng file (chỉ khi gỡ lỗi)", "mem_trace": "Đo RAM chi tiết", "cpu_prof": "Đo CPU khi tụt FPS",
    "gc_skip": "Bỏ qua Game Center khi mở game", "odr_auto_empty": "Tạo tag rỗng nếu thiếu", "odr_preinstall": "Tự cài tag ODR khi khởi động",
    "pad_on": "Tay cầm ảo kiểu Xbox", "gfx_preset": "Cấu hình iPhone 11 Pro Max", "gfx_thermal_cap": "Tự hạ xuống 20 FPS khi máy nóng",
    "gfx_heap_grow": "Không giữ sẵn RAM đồ họa", "mem_swap": "Dùng file tạm thay RAM", "cpu_workers": "Ưu tiên luồng phụ (bớt khựng)",
    "gfx_bench": "Đo độ nặng hiệu ứng", "gfx_show_fps": "Hiện FPS trên màn hình",
    "gfx_scale": ("Độ phân giải", [MD, "100%", "75%", "67%", "60%", "50%", "40%", "33%"]),
    "gfx_fps": ("Khóa FPS", ["Mặc định (30)", "20", "30", "60 (rất nóng máy)"]),
    "gpu_queue": ("Hàng đợi lệnh GPU", ["Mặc định (256)", "32 (như bản gốc)", "64", "128", "256", "512"]),
    "gfx_server_fps": ("Nhịp AI và luật chơi", ["Mặc định (30)", "25", "20", "15"]),
    "gfx_shadows": ("Bóng đổ", BT), "gfx_pointshadows": ("Bóng đổ đèn điểm", BT), "gfx_ssao": ("SSAO (bóng mờ ở góc)", BT),
    "gfx_dof": ("Độ sâu trường ảnh (DOF)", BT), "gfx_bloom": ("Bloom (ánh sáng lóe)", BT), "gfx_godrays": ("God rays (tia sáng)", BT),
    "gfx_lensflare": ("Lens flare (lóe ống kính)", BT), "gfx_motionblur": ("Motion blur (nhòe chuyển động)", BT), "gfx_cloth": ("Vải mô phỏng bằng GPU", BT),
    "gfx_shadowq": ("Chất lượng bóng đổ", [MD, "0 (đẹp nhất)", "1", "2 (nhẹ nhất)"]),
    "gfx_texture": ("Chất lượng texture", [MD, "0 (nét nhất)", "1", "2", "3 (nhẹ nhất)"]),
    "gfx_model": ("Chất lượng model", [MD, "0", "1", "2"]),
    "gfx_lighting": ("Chất lượng ánh sáng", [MD, "0 (đẹp nhất)", "1", "2 (nhẹ nhất)"]),
    "gfx_aa": ("Khử răng cưa (AA)", [MD, "0", "1", "2"]),
    "gfx_filter": ("Lọc texture", [MD, "0", "1", "2", "3", "4", "5", "6"]),
}


def vietnamese(specs):
    out, g, left = [], 0, set(TEXT)
    for p in specs:
        p, k = dict(p), p.get("Key")
        if p["Type"] == "PSGroupSpecifier":
            if g == len(GROUPS):
                sys.exit("LOI: thua nhom trong Root.plist")
            p["Title"], p["FooterText"] = GROUPS[g]
            g += 1
        elif k in TEXT:
            t = TEXT[k] if isinstance(TEXT[k], tuple) else (TEXT[k], None)
            if (t[1] is None) != ("Titles" not in p) or (t[1] and len(t[1]) != len(p["Values"])):
                sys.exit("LOI: so lua chon khong khop: " + k)
            p["Title"] = t[0]
            if t[1]:
                p["Titles"] = list(t[1])
            left.discard(k)
        elif k != "enable_icloud":              # muc goc cua game, co san ban dich
            sys.exit("LOI: muc chua co chu tieng Viet: %s" % k)
        out.append(p)
    if left or g != len(GROUPS):
        sys.exit("LOI: thieu muc trong Root.plist: %s, %d nhom" % (sorted(left), g))
    return out


def patch_plist(path, backup):
    raw = open(path, "rb").read()
    fmt = plistlib.FMT_BINARY if raw.startswith(b"bplist") else plistlib.FMT_XML
    d = plistlib.loads(raw)
    out = []
    for p in d["PreferenceSpecifiers"]:
        k = p.get("Key")
        if k == "clear_on_demand_resources_on_start" or p.get("Title") == "Debug":
            continue                    # bat nham la game xoa sach Documents/Data
        if k in ("gfx_preset", "odr_log_files", "gfx_server_fps", "gfx_bench", "gc_skip", "mem_trace", "gfx_heap_grow", "mem_swap", "cpu_prof", "gpu_queue", "cpu_workers", "swap_warm", "pad_on"):
            continue
        if k == "gfx_scale":
            out.append(toggle("pad_on", "Tay cam ao kieu Xbox (mo lai game)", True))
            out.append(toggle("gfx_preset", "Cau hinh iPhone 11 Pro Max", False))
        p = NEW.get(k, p)
        if p.get("Titles", [None])[0] == "Game tu chon":
            p = dict(p, Titles=["Mac dinh"] + p["Titles"][1:])
        out.append(p)
        if k == "gfx_thermal_cap":
            out.append(toggle("gfx_heap_grow", "Khong giu san RAM do hoa (tiet kiem RAM)", True))
            out.append(toggle("mem_swap", "Dung file tam thay RAM (cho map nang)", True))
            out.append(multi("gpu_queue", "Hang doi lenh GPU", ["Mac dinh (256)", "32 (nhu ban goc)", "64", "128", "256", "512"], [0, 32, 64, 128, 256, 512]))
            out.append(toggle("cpu_workers", "Uu tien luong phu (bot khung)", True))
            out.append(NEW["gfx_server_fps"])
            out.append(NEW["gfx_bench"])
        if k == "odr_log":
            out.append(toggle("odr_log_files", "Log tung file (chi khi go loi)", False))
            out.append(toggle("mem_trace", "Do RAM chi tiet (tim cho ton RAM)", True))
            out.append(toggle("cpu_prof", "Do CPU khi tut FPS (tim cho cham)", True))
            out.append(toggle("gc_skip", "Bo qua Game Center luc mo game", True))
    before = {p.get("Key"): (p.get("DefaultValue"), p.get("Values")) for p in out}
    out = vietnamese(out)
    if before != {p.get("Key"): (p.get("DefaultValue"), p.get("Values")) for p in out}:
        sys.exit("LOI: doi chu lam doi gia tri")
    d["PreferenceSpecifiers"] = out
    keys = [p["Key"] for p in out if "Key" in p]
    missing = [k for k in NEW if k not in keys] + [k for k in ("gfx_preset", "odr_log_files", "gc_skip", "mem_trace", "gfx_heap_grow", "mem_swap", "cpu_prof", "gpu_queue", "cpu_workers", "pad_on") if k not in keys]
    if missing or len(keys) != len(set(keys)):
        sys.exit("LOI: Root.plist khong nhu cho doi: " + str(missing))
    new = plistlib.dumps(d, fmt=fmt, sort_keys=False)
    if new == raw:
        print("Root.plist: da cap nhat tu truoc")
        return
    if not os.path.exists(backup):
        shutil.copy2(path, backup)
    open(path, "wb").write(new)
    print("Root.plist: da cap nhat (%d muc)" % len(keys))


def install_dylib(src, dst):
    b = open(src, "rb").read()
    if struct.unpack_from("<I", b)[0] != 0xFEEDFACF or ("Loaded " + VERSION + ".").encode() not in b:
        sys.exit("LOI: %s khong phai DOS2ODR %s" % (src, VERSION))
    open(dst, "wb").write(b)
    print("Dylib: da chep %s (%d byte)" % (VERSION, len(b)))


def make_ipa(build, out):
    root = os.path.join(build, "Payload")
    tmp, n = out + ".part", 0
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_STORED) as z:
        for d, dirs, files in os.walk(root):
            dirs.sort()
            z.write(d, os.path.relpath(d, build).replace(os.sep, "/") + "/")
            for f in sorted(files):
                full = os.path.join(d, f)
                rel = os.path.relpath(full, build).replace(os.sep, "/")
                if f.startswith("DOS2iOS") and f.endswith(".pak"):
                    continue                      # goi du lieu nam trong Documents/Data tren may, khong dong vao IPA
                zi = zipfile.ZipInfo.from_file(full, rel)
                zi.create_system = 3
                zi.external_attr = (0o100755 if f in (EXE, "DOS2ODR") else 0o100644) << 16
                with open(full, "rb") as src, z.open(zi, "w") as dst:
                    shutil.copyfileobj(src, dst, 1 << 20)
                n += 1
    os.replace(tmp, out)
    print("IPA: %s (%d file, %.2f GB)" % (out, n, os.path.getsize(out) / 1e9))


def main():
    a = argparse.ArgumentParser()
    a.add_argument("--build", default=BUILD)
    a.add_argument("--dylib")
    a = a.parse_args()
    app = os.path.join(a.build, *APPREL.split("/"))
    bak = lambda n: os.path.join(a.build, n + ".truoc_" + VERSION)
    if a.dylib:                                   # kiem tra truoc khi sua gi
        a.dylib = os.path.abspath(a.dylib)
        if not os.path.isfile(a.dylib):
            sys.exit("LOI: khong thay " + a.dylib)
    patch_exe(os.path.join(app, EXE), bak("Divinity_Original_Sin_2"))
    patch_plist(os.path.join(app, "Settings.bundle", "Root.plist"), bak("Root.plist"))
    if a.dylib:
        install_dylib(a.dylib, os.path.join(app, "Frameworks", "DOS2ODR.framework", "DOS2ODR"))
        make_ipa(a.build, os.path.join(a.build, "DOS2_iPhone_%s.ipa" % VERSION))


if __name__ == "__main__":
    main()
