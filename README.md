# Multi-thread HTTP/HTTPS Downloader (C)

---

## 中文说明 (Chinese)

### 📌 项目简介

这是一个 **用 C 语言编写的多线程 HTTP/HTTPS 下载器**，工作方式类似 **IDM / DAP**。

它通过 **HTTP Range Requests** 将文件拆分为多个区块（chunks），并使用 **多个线程并行下载**，从而显著提升下载速度，尤其是在服务器对单连接限速的情况下。

> ⚠️ 当前版本：**仅支持 Linux（For Now）**

---

### ✨ 功能特性

* 支持 **HTTP 和 HTTPS**
* 原生 **POSIX socket**
* **OpenSSL** 实现 TLS
* 多线程并行下载（pthread）
* 支持 `Accept-Ranges`
* **自动检测最佳线程数**（基于文件大小和服务器能力）
* 支持 **HTTP 重定向**（301/302/307/308）
* 实时进度显示：

  * 下载进度 %
  * 实时速度 (MB/s)
  * 已用时间
  * 预计剩余时间 (ETA)
* 自动获取文件大小及 Range 支持（1 字节 GET 请求）
* 自动预分配文件空间（`ftruncate`）
* 模块化结构（core / headers）
* **GUI 支持多个下载同时进行**（Nuklear + SDL3）
* **每个下载独立暂停 / 恢复 / 重试 / 删除**
* **会话持久化**：重启 GUI 后自动恢复未完成的下载列表
* **删除时清理 `.part` 和 `.part.meta` 文件**

---

### 🧵 线程工作原理

假设文件大小是 **1GB**，程序自动检测到 **16 个线程**（默认最大值）：

* 文件被平均分成 16 个区块
* 每个线程负责一个独立的字节区间，例如：

```
Thread 1  → bytes 0 - 67108863
Thread 2  → bytes 67108864 - 134217727
...
Thread 16 → bytes 1006632960 - 1073741823
```

每个线程：
1. 建立独立的 TCP / TLS 连接
2. 发送带 `Range` 头的 HTTP GET 请求
3. 只下载自己负责的字节区间
4. 使用 `pwrite()` 直接写入文件正确位置

所有线程并行工作，**最终组合成一个完整文件**。

> 线程数根据文件大小自动计算（每 **1 MB** 一个线程，最多 **16** 个）。  
> 也可以手动指定：`./out/downloader <url> <输出文件> <线程数>`

---

### 🛠 编译方法（Linux）

#### 依赖

```bash
# Arch
sudo pacman -S gcc make openssl

# Debian/Ubuntu
sudo apt install build-essential libssl-dev
```

#### 编译

```bash
make
```

生成的可执行文件位于：

```text
out/downloader
```

---

### ▶️ 使用方法

```bash
# 自动检测线程数（推荐）
./out/downloader <url> <输出文件>

# 手动指定线程数
./out/downloader <url> <输出文件> <线程数>
```

示例：

```bash
# 自动检测
./out/downloader https://speedtest.tele2.net/1GB.zip test.zip

# 手动 8 线程
./out/downloader https://speedtest.tele2.net/1GB.zip test.zip 8
```

---

### ⚠️ 注意事项

* 并非所有服务器都允许 Range 下载（程序会自动退回单线程）
* 使用过多线程可能导致服务器限速或临时封禁 IP
* 自动模式下，推荐线程数会根据文件大小自动调整（上限 16）

---

### 🔁 断点续传与校验

* 下载中的数据保存在 `<输出文件>.part`，状态保存在 `.part.meta`
* 中断后（Ctrl+C、断网、进程被杀），重新运行相同命令即可续传
* 仅当 URL、文件大小和 ETag / Last-Modified 未变化时续传；续传时沿用原线程数
* 每个区块失败后自动重试
* `--sha256 <hex>` 校验结果；`--insecure` 关闭 TLS 证书验证（不推荐）

---

### 🖥 图形界面（可选）

基于 Nuklear + SDL3。命令行版本不依赖 SDL。

```bash
sudo pacman -S sdl3     # Arch
make gui
./out/downloader-gui [url] [输出文件]
```

GUI 支持：

* **多个下载同时进行**，列表形式展示
* 每个任务独立显示进度、速度、ETA 和分片进度
* **暂停 / 恢复 / 重试 / 删除**按钮
* **会话持久化**：关闭后重新打开，未完成的下载会自动恢复
* **删除会清理** `<输出文件>`、`<输出文件>.part` 和 `<输出文件>.part.meta`

“Browse...” 按钮需要 `xdg-desktop-portal`（带后端）或 `zenity`；也可以直接手动输入路径。

---

### 📦 项目结构

```text
.
├── core/
│   ├── engine.c
│   ├── platform.c
│   ├── net.c
│   ├── state.c
│   ├── http.c
│   ├── downloader.c
│   └── util.c
├── headers/
│   ├── engine.h
│   ├── job.h
│   ├── platform.h
│   ├── net.h
│   ├── state.h
│   ├── http.h
│   └── config.h
├── main.c
├── gui/
│   └── gui.c
├── third_party/nuklear/
├── tests/
├── Makefile
└── out/
```

---

## ENGLISH

### 📌 Project Overview

This is a **multi-threaded HTTP/HTTPS downloader written in C**, similar in behavior to **IDM / DAP**.

It splits a file into multiple byte ranges and downloads them **in parallel using multiple threads**, which can dramatically improve download speed on servers that limit single connections.

> ⚠️ Current status: **Linux Only (For Now)**

---

### ✨ Features

* HTTP and HTTPS support
* Native **POSIX sockets**
* TLS via **OpenSSL**
* Multi-threaded downloading (pthread)
* HTTP `Range` support
* **Automatic thread count detection** (based on file size & server support)
* **HTTP redirect handling** (301/302/307/308)
* Real-time progress display:

  * Percentage
  * Download speed (MB/s)
  * Elapsed time
  * ETA
* Automatic file size & range support detection (1-byte ranged GET)
* Pre-allocated output file (`ftruncate`)
* Resume, per-chunk retry and SHA-256 verification
* Modular codebase (core / headers)
* **GUI with multiple simultaneous downloads** (Nuklear + SDL3)
* **Per-download Pause / Resume / Retry / Delete**
* **Session persistence**: unfinished downloads are restored after reopening the GUI
* **Delete cleans up `.part` and `.part.meta` files**

---

### 🧵 How Threads Work

Example:
File size = **1 GB**, auto-detected threads = **16** (default max)

* The file is split into 16 equal chunks
* Each thread downloads a specific byte range:

```
Thread 1  → bytes 0 - 67108863
Thread 2  → bytes 67108864 - 134217727
...
Thread 16 → bytes 1006632960 - 1073741823
```

Each thread:
1. Opens its own TCP/TLS connection
2. Sends an HTTP GET request with a `Range` header
3. Downloads only its assigned byte range
4. Writes data directly to the correct file offset using `pwrite()`

All threads run concurrently and **assemble the final file without locking**.

> Threads are automatically calculated (1 thread per **~1 MB**, capped at **16**).  
> You can still override: `./out/downloader <url> <output> <threads>`

---

### 🛠 Build Instructions (Linux)

#### Dependencies

```bash
# Debian/Ubuntu
sudo apt install build-essential libssl-dev

# Arch
sudo pacman -S gcc make openssl
```

#### Build

```bash
make
```

Binary output:

```text
out/downloader
```

---

### ▶️ Usage

```bash
# Auto-detect threads (recommended)
./out/downloader <url> <output_file>

# Manual thread count
./out/downloader <url> <output_file> <threads>
```

Example:

```bash
# Auto
./out/downloader https://speedtest.tele2.net/1GB.zip test.zip

# Manual 8 threads
./out/downloader https://speedtest.tele2.net/1GB.zip test.zip 8
```

---

### ⚠️ Notes

* Not all servers allow Range requests – the program falls back to single thread automatically.
* Too many threads may trigger server throttling or temporary IP bans.
* In auto mode, thread count scales with file size (max 16 by default).

---

### 🔁 Resume, Retry and Verification

* Data goes to `<output>.part`; progress is kept in `<output>.part.meta`
* After an interruption (Ctrl+C, network loss, killed process), run the same command again
* It only resumes if URL, size and ETag / Last-Modified still match; the original thread count is reused
* Each chunk is retried automatically
* `--sha256 <hex>` verifies the result
* TLS certificates are verified; `--insecure` disables that (not recommended)
* `make test` runs the end-to-end tests (needs Python 3 and the `openssl` command)

---

### 🖥 GUI (optional)

Built with Nuklear (vendored in `third_party/`) and SDL3. The CLI does not depend on SDL.

```bash
sudo pacman -S sdl3     # Arch
make gui
./out/downloader-gui [url] [output]
```

The GUI supports:

* **Multiple simultaneous downloads** in a scrollable list
* Per-download progress, speed, ETA and per-part progress
* **Pause / Resume / Retry / Delete** buttons
* **Session persistence**: unfinished downloads are restored after reopening the GUI
* **Delete cleans up** `<output>`, `<output>.part` and `<output>.part.meta`

The "Browse..." button needs `xdg-desktop-portal` (with a backend) or `zenity`; you can always type the path.

Both front ends use the engine in `headers/engine.h`: `dl_start`, `dl_poll`, `dl_cancel`, `dl_free`.

---

### 🚧 Future Improvements

* Build and test on Windows (the code path in `core/platform.c` has never been compiled)
* Chunked responses of unknown size
* Dynamic re-splitting of slow chunks
* HTTP/2 support

---

### 🧠 Final Note

This project is a **real networking MVP**, not a toy example.  
It demonstrates low-level networking, TLS, concurrency, and performance-oriented file I/O.

With recent updates, it now **automatically adapts** to the server and file size, making it even easier to use.  
Enjoy fast downloads!
