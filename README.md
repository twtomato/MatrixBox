# MatrixBox

**一台用「卡片」定義顯示內容的 DIY 點陣 LED 顯示器。** 不用寫程式，用手機網頁新增卡片，就能顯示時間、天氣、任何 API 的數值、MQTT 感測器資料或推播訊息。

*A DIY LED matrix display you program with cards: clock, weather, any JSON API, MQTT sensors and push messages — configured from your phone, no coding.*

- 實測文章（數位天堂論壇）：<https://digiland.tw/viewtopic.php?id=3539>
- 示範影片（YouTube）：<https://www.youtube.com/watch?v=R-nTtIwxaPg>

*Hands-on write-up (Traditional Chinese) and demo video: links above.*

> 狀態：v0.1.2。已在 ESP8266 參考套件、ESP32-C3 SuperMini＋FC-16 模組上實測；ESP32 可編譯，尚未上實機。

## 特色
- **卡片播放清單**：時鐘、日期、文字、倒數、任意 JSON API、MQTT、天氣、幣價、板上溫度。每張卡可設停留秒數、進出場效果、顯示時段與條件（例：室溫不在 16～30°C 就閃爍）。
- **任意 JSON 來源**：網址＋欄位路徑＋格式（`{value:,.0f}`），網頁上一鍵「測試」看抓到什麼。
- **MQTT**：卡片訂閱 topic 即時顯示；事件規則收到特定訊息立即插播（例：`state == open` → 閃爍 DOOR OPEN）。
- **推播**：`/api/message?token=…&text=…` 或 MQTT `matrixbox/<名稱>/message`。給腳本或 AI 助理的完整說明見 [docs/PUSH-API.md](docs/PUSH-API.md)。
- **範本分享**：金鑰另外存放（卡片裡只寫 `{secret:名稱}`），匯出的卡片清單可以直接貼到論壇。
- **一個韌體接各種硬體**：接腳、模組片數、8 種模組方向都在網頁上設定，有方向測試。
- ESP8266／ESP32／ESP32-C3。
  - ESP8266 記憶體只夠一條加密連線：MQTT 走 TLS 時，抓 HTTPS 卡片的那幾秒會先斷開 MQTT、抓完自動重連（實測約 2 秒，最多漏一筆訊息）。不想有空檔請用 ESP32，或 MQTT 改走區網不加密的 1883。

## 參考硬體
市售 ESP8266 點陣時鐘套件（ESP-12＋4×MAX7219 32×8＋DS3231），電路來自開源專案 [hack_clock](https://github.com/hack-apollo/hack_clock)：CLK=GPIO14、DIN=GPIO13、CS=GPIO15、DS3231 SDA=5／SCL=4、按鈕=GPIO0。
我們的套件另有水銀開關（GPIO16，自動轉正），hack_clock v2.2 電路沒有；沒有的板子在網頁「硬體」把「水銀開關 GPIO」設成 -1。
也支援 D1 mini、ESP32 DevKit、ESP32-C3 搭配 FC-16 等 MAX7219 模組。

ESP32-C3 SuperMini（已實測）：MAX7219 VCC 接 **5V**（不要接 3V3）、CLK=GPIO4、DIN=GPIO6、CS=GPIO7；DS3231（可不接）SDA=GPIO5、SCL=GPIO10、VCC 接 3V3；按鈕用板上的 BOOT（GPIO9）。不要用 GPIO2／8／9 接外部電路（開機模式腳，8 是板載 LED）。ESP32／ESP32-C3 的模組型號預設 FC-16。

## 燒錄
不用裝開發環境：到 Releases 下載 `…-full.bin`，用瀏覽器（esptool-js）或 esptool 從 `0x0` 燒進去；之後用手機網頁更新。步驟見 [docs/FLASHING.md](docs/FLASHING.md)。

自己編譯：
```
pio run -e esp8266 -t upload      # 韌體
pio run -e esp8266 -t uploadfs    # 網頁 App（LittleFS，會清掉設定）
```
ESP32：把 `esp8266` 換成 `esp32` 或 `esp32c3`。

## 第一次使用
1. 開機後時鐘捲動 `SETUP  Wi-Fi: MatrixBox-XXXX`，手機連上這個熱點，會自動跳出設定頁。
2. 填 Wi-Fi 與管理密碼（帳號 `admin`），儲存後重開機。
3. 時鐘捲動 IP；手機開 `http://matrixbox.local` 或該 IP。

按鈕：短按下一張；長按 2 秒顯示 IP；長按 10 秒放開清除 Wi-Fi。

## 格式符號
| 寫法 | 意思 |
|---|---|
| `{value}` `{temp}` | 欄位原值 |
| `{value:.1f}` | 小數一位 |
| `{value:,}` `{value:,.0f}` | 千分位 |
| `{icon:heart}` | 圖示：heart btc deg bell up down drop |
| `{secret:owm}` | 金鑰（只能用在網址與標頭） |

## API
| 方法 | 路徑 | 用途 |
|---|---|---|
| GET/PUT | `/api/config` | 設定 |
| GET/PUT | `/api/cards` | 卡片清單 `{"matrixbox":1,"cards":[…],"rules":[…]}` |
| POST | `/api/control` | `{"action":"next|prev|preview|brightness|orient|reboot"}` |
| POST/GET | `/api/message` | 插播 `{"text","priority":"high","effect":"blink","repeat","hold"}`（說明見 [docs/PUSH-API.md](docs/PUSH-API.md)） |
| POST/GET | `/api/test` | 試抓一張 json 卡 |
| GET | `/api/state` `/api/frame` | 狀態、目前畫面 |
| PUT | `/api/secrets` | `{"name","value"}` |
| POST | `/update` | OTA |

## 授權
MIT。使用的函式庫：MD_Parola／MD_MAX72XX（LGPL-2.1）、ESPAsyncWebServer（LGPL-3.0）、ArduinoJson（MIT）、PubSubClient（MIT）、RTClib（MIT）。
