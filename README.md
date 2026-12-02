# dos2-ios

Dylib vá On-Demand Resources (ODR) để chạy bản iPad của Divinity: Original Sin 2 trên iPhone.

- Ép `NSBundleResourceRequest` luôn báo thành công.
- Chuyển hướng file `<app>/Data/...` sang `<Documents>/Data/...` nếu file không có trong app.
- Báo dung lượng trống giả để qua bước kiểm tra của game.
- Ghi log ra `Documents/dos2odr.log` (tiền tố `[DOS2ODR]` trong syslog).

Build: GitHub Actions → tab **Actions** → workflow `build-dylib` → tải artifact `DOS2ODR`.
Chèn: Sideloadly → Advanced options → Inject dylibs/frameworks → chọn `DOS2ODR.dylib`.

Công tắc (Cài đặt iOS → Divinity 2): `odr_bypass`, `fake_free_space`, `odr_log`.
