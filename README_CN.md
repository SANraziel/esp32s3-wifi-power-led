# esp32s3-wifi-power-led - GTSWIFI 默认版

这是一个面向 **ESP32-S3 + ESP-IDF v5.2 + GitHub Codespaces** 的示例工程。本版本已将代码中的默认硬编码 WiFi 设置为：

- 默认 SSID：`GTSWIFI`
- 默认密码：`12345678`

如果 NVS 中已经保存过 WiFi 配置，设备会优先使用 NVS；只有 NVS 中没有配置时，才使用上述默认 WiFi。

## 功能概述

- 开机后立即将 `GPIO40` 设置为高电平，作为 `POWER` 保持输出。
- 启动后优先从 NVS 读取 WiFi SSID/密码并自动连接。
- 如果 NVS 中没有 WiFi 配置，则使用默认 WiFi：`GTSWIFI / 12345678`。
- 长按 `GPIO1`（SY_MINUS / SY-）约 3 秒进入 WiFi 配网模式。
- 配网模式启动 SoftAP：
  - SSID：`ESP32S3-SETUP`
  - 密码：`12345678`
- 手机或电脑连接该 AP 后，浏览器打开 `http://192.168.4.1/`，可扫描/选择 SSID 并输入密码。
- 保存后 WiFi 信息写入 NVS，并尝试连接 STA。
- WiFi 连接并获取 IP 后：
  - `GPIO13` (`LP_EN`) 输出高电平。
  - `GPIO21` (`EN_LED`) 输出高电平。
- 长按 `GPIO3` (`KEYPOW`) 约 3 秒关机：
  - `GPIO21` 拉低。
  - `GPIO13` 拉低。
  - `GPIO40` 拉低。

## 引脚映射

| 功能 | GPIO | 说明 |
|---|---:|---|
| POWER | GPIO40 | 开机立即拉高，关机时拉低 |
| LP_EN | GPIO13 | WiFi 获取 IP 后拉高 |
| EN_LED | GPIO21 | WiFi 获取 IP 后拉高，点亮 LED 相关使能 |
| SY_MINUS / SY- | GPIO1 | 长按 3 秒进入 WiFi 配网 |
| KEYPOW | GPIO3 | 长按 3 秒关闭输出电源 |

## 重要硬件注意事项

1. `GPIO3` 是 ESP32-S3 的 strapping pin，可能影响启动模式。实际产品中使用前必须确认外围电路不会干扰启动。
2. `GPIO1` 常用于 UART0 TXD，可能与下载、日志串口或调试功能冲突。使用前请确认硬件设计。
3. 用户提供的原理图图片分辨率较低，本工程按需求指定的 GPIO 实现，实际量产前必须再次核对原理图和 PCB。
4. 所有按键默认按下为低电平，代码启用了内部上拉。如果硬件已外接不同电平逻辑，需要修改 `button_pressed()` 或 GPIO 配置。

## GitHub Codespaces 使用方法

### 1. 上传到 GitHub

解压 ZIP 后，将整个 `esp32s3-wifi-power-led` 目录提交到 GitHub 仓库：

```bash
git init
git add .
git commit -m "Initial ESP32-S3 WiFi power LED project"
git branch -M main
git remote add origin https://github.com/<你的用户名>/esp32s3-wifi-power-led.git
git push -u origin main
```

### 2. 创建 Codespace

在 GitHub 仓库页面点击 **Code**，选择 **Codespaces**，再点击 **Create codespace on main**。

`.devcontainer/devcontainer.json` 使用镜像：

```text
espressif/idf:release-v5.2
```

### 3. 设置目标并构建

Codespace 打开后，在终端执行：

```bash
idf.py set-target esp32s3
idf.py build
```

## 修改默认 WiFi

打开 `main/main.c`，修改以下两行：

```c
#define DEFAULT_WIFI_SSID "GTSWIFI"
#define DEFAULT_WIFI_PASS "12345678"
```

注意：如果 NVS 中已有旧的配网信息，会优先使用旧配置。若要恢复默认 WiFi，可擦除 NVS/整片 Flash，或进入配网页面重新保存。

## WiFi 配网流程

1. 上电启动设备。
2. 长按 `GPIO1` 对应按键约 3 秒。
3. 设备进入 SoftAP 配网模式。
4. 手机/电脑连接 WiFi：`ESP32S3-SETUP`，密码：`12345678`。
5. 浏览器打开：`http://192.168.4.1/`。
6. 页面会扫描附近 WiFi，选择 SSID 或手动输入 SSID，填写密码后保存。
7. 设备将 SSID/密码保存到 NVS，并尝试连接。
8. 获取 IP 后，`LP_EN` 与 `EN_LED` 输出高电平。

## 本地烧录说明

Codespaces 在云端运行，一般不能直接访问本地 USB 串口。建议在 Codespaces 编译后下载 bin 文件到本地再烧录。

构建后常见文件：

- `build/bootloader/bootloader.bin`
- `build/partition_table/partition-table.bin`
- `build/esp32s3-wifi-power-led.bin`

本地烧录示例：

```bash
esptool.py --chip esp32s3 -p /dev/ttyUSB0 -b 460800   --before default_reset --after hard_reset write_flash -z   0x0 bootloader.bin   0x8000 partition-table.bin   0x10000 esp32s3-wifi-power-led.bin
```

Windows 端口可能是 `COM3`，macOS 可能是 `/dev/cu.usbserial-xxxx`，Linux 可能是 `/dev/ttyUSB0` 或 `/dev/ttyACM0`。

## 串口日志

如果在本地 ESP-IDF 环境中使用：

```bash
idf.py -p /dev/ttyUSB0 flash monitor
```

退出 monitor：按 `Ctrl+]`。

## 代码结构

- `main/main.c`：GPIO 控制、WiFi STA、SoftAP 配网、HTTP 页面、NVS 保存、长按按键轮询。
- `main/CMakeLists.txt`：声明 ESP-IDF 组件依赖。
- `.devcontainer/devcontainer.json`：GitHub Codespaces ESP-IDF v5.2 环境。
- `sdkconfig.defaults`：ESP32-S3 和常用安全默认配置。

本项目不包含任何二进制编译产物。
