# dos2-ios

Dylib vá On-Demand Resources (ODR) để chạy bản iPad của Divinity: Original Sin 2 trên iPhone.

- Ép `NSBundleResourceRequest` luôn báo thành công.
- Chuyển hướng file `<app>/Data/...` sang `<Documents>/Data/...` nếu file không có trong app.
- Báo dung lượng trống giả để qua bước kiểm tra của game.
- Đồ hoạ, độ phân giải và khoá FPS chỉnh trong Cài đặt iOS (v3.11, `src/DOS2Engine.h`, chỉ cho bản 3.6.72 build 4530).
- Đo CPU từng luồng và giảm nhịp luồng AI/luật chơi (v3.12, `src/DOS2Cpu.h`, cùng bản 3.6.72).
- Đo GPU/RAM, bật tắt hiệu ứng ngay khi đang chơi, tự đo chi phí từng hiệu ứng (v3.12, `src/DOS2Gpu.h`).
- Đo RAM theo từng đoạn mã và từng loại bộ nhớ đồ hoạ (v3.13, `src/DOS2Mem.h`), bỏ qua Game Center lúc mở game (v3.13, `src/DOS2GameCenter.h`).
- Không giữ sẵn 245 MB RAM đồ hoạ, cấp từng khối 16 MB khi cần (v3.14, `src/DOS2Heap.h`).
- Đưa dữ liệu lớn của engine sang bộ nhớ có file tạm phía sau, không tính vào hạn mức RAM của iOS (v3.15, `src/DOS2Swap.h`).
- Tay cầm ảo bố cục Xbox trên màn hình (v3.19, `src/DOS2Pad.h`, `src/DOS2PadCore.h`): giữ nút tròn giữa cạnh trên 0,5 giây để chỉnh vị trí, cỡ, độ rõ, tốc độ xoay và rung. Không có cần phải: vuốt chỗ trống trên màn hình để xoay (ngang) và phóng (dọc); kéo ngang một đoạn ngắn rồi giữ yên thì camera tự quay tiếp tới khi thả tay (v3.21). D-pad tách thành 4 nút rời, mỗi nút dời, chỉnh cỡ và ẩn riêng được (v3.20). Nối tay cầm thật thì nút trên màn hình biến mất, game vẫn chỉ thấy một tay cầm. Game khoá chế độ tay cầm/cảm ứng từ lúc mở, nên muốn chơi cảm ứng thì tắt `pad_on` rồi mở lại game.
- Trang Video trong menu Options của game (v3.22, `src/DOS2Video.h`): bản iPad vẫn còn trang này, chỉ không vẽ nút. Bấm Accept thì các mục vừa đổi được lưu vào cùng chỗ với app Cài đặt. Hiệu ứng, bóng đổ, ánh sáng, khử răng cưa đổi ngay; độ phân giải và texture đổi ở lần mở game sau. Kiểu cửa sổ và V-sync không có tác dụng trên iPhone.
- Nút con mắt để ẩn hẳn khung thoại (v3.22): chỉ hiện lúc đang thoại, bấm lần nữa thì khung hiện lại, hết thoại thì tự trở về hiện. Kéo nút để dời chỗ. Khung chỉ bị bỏ vẽ, game vẫn nhận nút bấm như thường.
- Ghi log ra `Documents/dos2odr.log` (tiền tố `[DOS2ODR]` trong syslog).

Build: GitHub Actions → tab **Actions** → workflow `build-dylib` → tải artifact `DOS2ODR`.
Đóng IPA: `python tools/va_ipa.py --dylib DOS2ODR.dylib` (vá file chạy, cập nhật menu Cài đặt, đóng IPA), rồi cài đè bằng iloader.

Công tắc chính (Cài đặt iOS → Divinity 2): `odr_bypass`, `fake_free_space`, `odr_log`, `gfx_preset`, `gfx_scale`, `gfx_fps`, `gfx_thermal_cap`, `gfx_server_fps`, `gfx_bench`, `mem_trace`, `gc_skip`, `gfx_heap_grow`, `mem_swap`, `pad_on`.

Repo chỉ chứa mã, không chứa dữ liệu hay file chạy của game.
