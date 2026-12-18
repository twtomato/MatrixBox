# 燒錄與更新

不需要安裝開發環境，到 GitHub 的 Releases 頁下載對應晶片的 `.bin` 就能燒。

## 要下載哪個檔

| 檔名 | 用途 |
|---|---|
| `matrixbox-<版本>-esp8266-full.bin` | **第一次燒錄**（USB），從位址 `0x0` 寫入。內含韌體＋網頁 App。會清掉原本的設定。 |
| `matrixbox-<版本>-esp8266-ota-firmware.bin` | 之後用手機網頁更新韌體，設定保留。 |
| `matrixbox-<版本>-esp8266-ota-littlefs.bin` | 之後用手機網頁更新網頁 App，設定、卡片、金鑰保留。 |

ESP32 DevKit 用 `esp32`、ESP32-C3 用 `esp32c3` 的檔案，用法相同。`SHA256SUMS.txt` 可以核對下載是否完整。

> v0.1.2 已在 ESP8266 參考套件、ESP32-C3 SuperMini 上實測；ESP32 編譯通過，尚未上實機。

## 第一次燒錄

### 方法一：瀏覽器（Chrome 或 Edge）
1. 用 USB 線接上電腦，讓板子進入下載模式（見下方）。
2. 開 Espressif 官方的網頁燒錄工具 https://espressif.github.io/esptool-js/ 。**「WebUSB (CH340)」不要勾**（那是給 Android 用的；Windows／macOS／Linux 勾了反而連不上）。
3. **Program** 區的 Baudrate 選 `460800`（下面 Console 區的 115200 不用動），按 **Connect**，選板子的 USB 序列埠（例如 `USB-SERIAL CH340`；藍牙序列埠不要選）。連上後會顯示 `Connected to device: ESP8266EX`。
   - 也可以先按 Connect，看到 `Connecting...` 時再進下載模式，網頁會自動接上。
4. Flash Address 填 `0x0`，檔案選 `…-full.bin`。Flash Mode／Frequency／Size 維持 `keep`，不用勾 Erase all。按 **Program**。
5. 完成後按一下重置鍵（或拔插 USB）。

esptool-js 只用在第一次燒錄。之後的更新請看下方「之後更新」，不要用 esptool。

### 方法二：命令列（esptool）
```
pip install esptool
esptool --chip esp8266 --baud 460800 write_flash 0x0 matrixbox-0.1.1-esp8266-full.bin
```
ESP32 把 `esp8266` 換成 `esp32`，ESP32-C3 換成 `esp32c3`。舊版 esptool 的指令是 `esptool.py`。

### 怎麼進下載模式
| 板子 | 做法 |
|---|---|
| ESP8266 點陣時鐘參考套件 | 按住 SW2（GPIO0）→ 按一下 SW1（重置）→ 放開 SW2 |
| D1 mini、NodeMCU | 通常會自動進入；不行就按住 FLASH 再按 RST |
| ESP32 DevKit | 通常會自動進入；不行就在出現 `Connecting...` 時按住 BOOT |
| ESP32-C3（內建 USB） | 按住 BOOT 再插 USB，或按住 BOOT 按一下 RST；燒完要**手動按一下 RST** 才會開始執行（SuperMini 實測自動重開無效） |

## 之後更新（不用 esptool、不用接線）
1. 手機開 `http://matrixbox.local`（或時鐘顯示的 IP），登入帳號 `admin`。
2. 「系統」→「韌體更新」，先選 `…-ota-firmware.bin`，等時鐘重開（約 45 秒）。
3. 網頁 App 也有更新時，再選 `…-ota-littlefs.bin`。網頁是靠檔名裡的 `littlefs` 判斷要更新網頁檔案，**請不要改檔名**。
4. 兩種更新都會保留 Wi-Fi、卡片和金鑰。`…-full.bin` 不能用網頁更新。
5. 不要用 esptool 經 USB 燒 ota 檔或 full.bin 來更新：USB 燒錄直接覆寫 flash，不會經過保留設定的步驟，設定可能被清掉。

## 自己編譯
```
pio run -e esp8266 -t upload      # 韌體
pio run -e esp8266 -t uploadfs    # 網頁 App（會清掉設定）
```
產生 Release 用的檔案：
```
~/.platformio/penv/Scripts/python scripts/release.py      # Windows
~/.platformio/penv/bin/python scripts/release.py          # macOS／Linux
```
檔案輸出在 `dist/`。

## 燒錄位址（給想自己拆檔的人）
| 晶片 | 開機程式 | 分割表 | boot_app0 | 韌體 | 網頁 App（LittleFS） |
|---|---|---|---|---|---|
| ESP8266（4 MB，4m2m） | — | — | — | `0x0` | `0x200000` |
| ESP32（4 MB，min_spiffs） | `0x1000` | `0x8000` | `0xE000` | `0x10000` | `0x3D0000` |
| ESP32-C3（4 MB，min_spiffs） | `0x0` | `0x8000` | `0xE000` | `0x10000` | `0x3D0000` |
