# Hướng dẫn build module driver trên GitHub Actions

Mục tiêu bước này: build module "hello" bằng đúng toolchain + đúng config kernel đang chạy
(Aigis 4.14.357 của máy SM-A325F), để kiểm chứng module build ra nạp được vào kernel.
Nếu bước này OK, bước sau tôi sẽ thay bằng driver đọc/ghi bộ nhớ thật.

## 1. Fork repo

Mở https://github.com/Najip/KernelSU_SUSFS_Samsung_SM-A325X
Bấm **Fork** (góc phải) → Create fork. Repo fork sẽ có địa chỉ:
`https://github.com/<tên-tài-khoản>/KernelSU_SUSFS_Samsung_SM-A325X`

## 2. Bật Actions trên fork

Vào tab **Actions** của fork → bấm nút xanh
"**I understand my workflows, go ahead and enable them**".

## 3. Upload file

Trong fork, bấm **Add file → Upload files**, kéo thả từ thư mục này:
- `kconfig_aigis`
- thư mục `driver` (gồm `hello.c`, `Makefile`)

Bấm **Commit changes**.

## 4. Tạo workflow

Trong fork: **Add file → Create new file**.
Ô tên file nhập đúng:
`.github/workflows/driver-build.yml`
Rồi dán toàn bộ nội dung file `.github/workflows/driver-build.yml` trong thư mục này.
Bấm **Commit changes**.

## 5. Chạy

Tab **Actions** → chọn workflow **Build driver module** (bên trái)
→ bấm **Run workflow** → **Run workflow**.

Build mất khoảng 20–40 phút (clone kernel + prepare + build module).

## 6. Lấy kết quả

Khi run xong (dấu tích xanh), mở run đó → mục **Artifacts** →
tải **rt-module** (file zip chứa `hello.ko`).
Giải nén lấy `hello.ko`, gửi lại cho tôi (hoặc báo tôi đường dẫn nếu để trên máy).

Nếu run lỗi (dấu X đỏ): mở log bước lỗi, copy đoạn cuối (khoảng 40 dòng) gửi tôi.

## Ghi chú

- Không cần đưa mật khẩu/token GitHub cho bất kỳ ai.
- File `kconfig_aigis` là config chính xác lấy từ kernel đang chạy trên máy bạn
  (`/proc/config.gz`), gồm `CONFIG_LOCALVERSION=" Aigis - DEATH"`,
  `FORCE_LOAD=y`, `MODVERSIONS=y`.
- Workflow dùng đúng clang 14 (ZyC) và tag `-forkby-gh.Najip` như kernel đang chạy,
  nên vermagic của module sẽ trùng kernel.
