# MatrixBox 規格 v0.1（草稿）

> 一句話：**一台用「卡片」定義顯示內容的 DIY 點陣 LED 顯示器。** 不寫程式，用手機網頁新增卡片，就能顯示時間、天氣、任何 API 的數值或推播訊息。
> 對象：創客。開源（MIT），放 GitHub＋數位天堂論壇。

---

## 1. 目標與非目標

**v0.1 要做到**
- 燒一個韌體，在網頁上設定就能適配常見的 ESP8266／ESP32＋MAX7219 硬體。
- 用手機網頁管理「卡片播放清單」：新增、編輯、排序、預覽、匯出／匯入。
- 任意 JSON API 當資料來源（網址＋欄位路徑＋格式），不需改韌體。
- 對外推播介面（HTTP），讓腳本、手機捷徑、Home Assistant 推訊息。
- **MQTT 訂閱**：卡片可以指定 topic＋欄位，即時顯示感測數值；也可以設「事件規則」，收到特定訊息就插播（§4.5）。
- 瀏覽器一鍵燒錄（ESP Web Tools）。

**v0.1 不做（排到之後）**
- 中文顯示（需要 16 px 高的面板，見 §10）。
- Home Assistant 自動探索、圖示編輯器、YouTube 訂閱數、雲端與正式 App。

## 2. 參考硬體

市售 ESP8266 點陣時鐘套件（大、小兩款同電路），也就是 [hack_clock](https://github.com/hack-apollo/hack_clock) v2.2 的硬體。**MatrixBox 不使用其 GPL 程式碼**，只相容它的接線。下表依 v2.2 電路網表（hardware/hack_clock.net）核對。

| 項目 | 規格 | 來源 |
|---|---|---|
| 主控 | ESP-12（ESP8266，4 MB flash） | 電路網表 U3 |
| 點陣 | 4 × MAX7219＋8×8，共 32×8 | LED1～LED4 |
| 點陣接線 | CLK = GPIO14、DIN = GPIO13、CS = GPIO15 | 網表 /CLK /DIN /CS |
| RTC | DS3231（SDA = GPIO5、SCL = GPIO4），內建溫度 | 網表 U4 |
| USB | CH340N、USB-C | 網表 U2 |
| 按鈕 | SW1 = RST（不可用）；**SW2 = GPIO0**（開機後可當按鈕） | 網表 SW1／SW2 |
| 水銀開關 | GPIO16（擺正時低電位），翻轉自動轉 180° | **v2.2 網表沒有**（GPIO16 未接）；我們的套件有 |

**其他支援的 DIY 組合（v0.1）**：D1 mini／NodeMCU（ESP8266）、ESP32 DevKit、ESP32-C3（SuperMini 已實測）；MAX7219 模組 FC-16、ICStation、Generic、Parola 四種型號；4～8 片。接腳、型號、片數、旋轉都在網頁設定。

## 3. 架構

```
┌──────────── 手機網頁（存在板子 LittleFS，gzip）────────────┐
│  卡片清單 / 卡片編輯 / 預覽 / 硬體設定 / 金鑰 / 匯出匯入    │
└───────────────┬─────────────────────────────────────────────┘
                │ REST (JSON)
┌───────────────▼──────────────── 韌體 ───────────────────────┐
│ Web Server ─ Config Store(LittleFS: config.json, cards.json, │
│              secrets.json)                                   │
│ Card Engine ─ 輪播排程、條件、插播佇列                        │
│ Data Fetcher ─ 依卡片 refresh 間隔抓資料、快取最新值          │
│ Renderer ─ 字型、效果（MD_Parola）                            │
│ Display Driver（抽象層）─ v0.1: MAX7219；之後: 64×16、HUB75   │
│ Time ─ NTP＋時區；有 DS3231 時斷網也走時                      │
│ Button ─ GPIO0 短按/長按                                      │
└──────────────────────────────────────────────────────────────┘
```

- **顯示抽象層**：卡片與網頁只認「寬×高像素」，不認 MAX7219。換面板只換 driver。
- **抓資料與顯示分開**：抓資料在背景依各卡片的間隔進行，顯示只讀快取值；API 掛掉時顯示最後一次的值（可設定加上「?」標記），不會卡住畫面（修正 BTC_Clock_effect 的毛病）。

## 4. 卡片

### 4.1 類型（v0.1）

| type | 用途 | 主要欄位 |
|---|---|---|
| `clock` | 時間 | `style`: `hhmm_ss`（大字時:分＋小字秒，預設）／`hhmm`／`12h` |
| `date` | 日期 | `format`：`MM-DD ddd`、`YYYY.MM.DD` 等 |
| `text` | 固定文字 | `text` |
| `json` | 任意 API 的數值 | `url`、`path`、`format`、`refresh_s`、`headers` |
| `weather` | 天氣（內建 json 範本，預設 Open-Meteo 免金鑰；另有 OpenWeather 範本，金鑰參照 `{secret:owm}`） | `latitude`、`longitude`、`format` |
| `crypto` | 幣價（內建 json 範本，CoinGecko 免金鑰） | `coin`、`vs` |
| `countdown` | 倒數 | `target`（日期時間）、`format`（`{d}D {h}H`） |
| `rtc_temp` | DS3231 板上溫度 | `offset` |
| `mqtt` | 訂閱 MQTT topic 的即時數值 | `topic`、`path`／`paths`、`format`、`stale_s`、`missing` |

### 4.2 共通欄位

```json
{
  "id": "c3",
  "type": "json",
  "name": "台幣匯率",
  "enabled": true,
  "duration_s": 6,
  "effect_in": "scroll_left",
  "effect_out": "fade",
  "speed": 40,
  "align": "center",
  "schedule": { "days": "1-5", "from": "08:00", "to": "18:00" },
  "when": { "op": ">", "value": 100000, "then": "blink" },

  "url": "https://api.example.com/rate?base=USD",
  "path": "rates.TWD",
  "format": "USD {value:.2f}",
  "refresh_s": 600
}
```

- `path`：點號路徑＋陣列索引，例如 `data[0].price`。
- `format`：`{value}`、`{value:.1f}`、`{value:,}`（千分位）；多欄位用 `paths: {"t":"main.temp","h":"main.humidity"}` 搭配 `{t}°C {h}%`。
- `schedule`／`when` 都可省略。`when.then`：`show`（只在條件成立時出現）、`blink`、`invert`。
- 文字超過寬度自動捲動。

### 4.3 金鑰與範本分享
- 金鑰存在 `secrets.json`，卡片裡只寫 `{secret:名稱}`。**匯出卡片清單不含金鑰**，可以直接貼到論壇分享。
- 匯出格式：`{"matrixbox": 1, "cards": [...]}`；匯入時缺的金鑰會列出來請使用者填。

### 4.4 插播訊息
- `POST /api/message` `{"text":"Server down","repeat":3,"effect":"blink","priority":"high"}`
- 插在目前卡片播完之後；`priority: high` 立即打斷。佇列最多 8 則。
- `hold`（0–60 秒）：放得下時靜止顯示這麼久；太長時先停在開頭再捲完（Parola 對超寬文字不套用 pause，韌體用 PH_HOLD 自己計時）。數字欄位接受字串（GET 網址參數）。

### 4.5 MQTT

**連線設定（全域一組 broker）**：host、port、TLS（開／關）、帳號、密碼（存 `secrets.json`）、client id（預設 `matrixbox-XXXX`）。斷線自動重連，網頁「系統」頁顯示連線狀態。

**`mqtt` 卡片**：收到訊息就更新快取值，輪播到這張卡時顯示最新值。

```json
{
  "id": "living",
  "type": "mqtt",
  "name": "客廳溫溼度",
  "topic": "home/livingroom/sensor",
  "paths": { "t": "temp", "h": "hum" },
  "format": "{t}{icon:deg}C  {h}%",
  "font": "small",
  "missing": "--",
  "stale_s": 120,
  "when": { "field": "t", "op": "outside", "value": [16, 30], "then": "blink" },
  "duration_s": 8
}
```

- `missing`：欄位不在 payload 裡時顯示的文字。有些裝置在感測器沒資料時會**直接省略欄位**（不是送 0），這時要顯示 `--`，不能沿用舊值。
- 巢狀 JSON 用點號寫路徑，例如 `{"sensors":{"temp":{"value":25}}}` 寫 `sensors.temp.value`；陣列用 `[0]`。
- `stale_s`：超過 N 秒沒收到新訊息，數值改顯示 `missing` 加 `?`，避免顯示過期數據。
- `when` 可指定欄位，`outside` 代表落在範圍外（例：室溫不在 16～30°C 就閃爍）。
- topic 可用萬用字元 `+`／`#`；payload 不是 JSON 時，`path` 留空就顯示整段文字。

**事件規則（插播）**：不屬於任何卡片，收到符合的訊息就觸發 §4.4 的插播。

```json
{
  "id": "door",
  "topic": "home/door/front",
  "match": { "path": "state", "op": "==", "value": "open" },
  "message": { "text": "DOOR OPEN", "effect": "blink", "priority": "high", "repeat": 5 }
}
```

**MatrixBox 自己的 topic**（可關）：
- 訂閱 `matrixbox/<id>/message`：等同 `POST /api/message`，從外網推訊息不用開 port。
- 發佈 `matrixbox/<id>/state`（retain）：目前卡片、IP、heap。

**限制與安全**
- ESP8266 上 MQTT over TLS 約占 20 KB heap，再加 HTTPS 抓資料會很緊：ESP8266 建議在區網用 1883、或卡片只用 MQTT 不用 HTTPS；**要接 TLS broker 建議用 ESP32**。
- 感測資料可能涉及隱私：文件建議為顯示器建**唯讀帳號**，ACL 只允許訂閱需要的 topic。
- 分享範本時，topic 裡的設施／裝置 ID 和 broker 位址不匯出（與金鑰同樣處理）。

## 5. 網頁 App（手機優先）

| 頁面 | 內容 |
|---|---|
| 首頁 | 目前顯示中的卡片、亮度滑桿、插播一則訊息 |
| 卡片清單 | 拖曳排序、開關、複製、刪除；「預覽」按鈕讓時鐘立刻顯示該卡 |
| 卡片編輯 | 依 type 顯示欄位；json 卡有「測試」按鈕：板子實際抓一次，顯示抓到的值或錯誤 |
| 硬體 | 主控、接腳、模組型號、片數、旋轉；**方向測試**（依序試 4 種型號）；按鈕功能 |
| 時間 | 時區（預設 Asia/Taipei）、NTP、夜間自動調暗時段 |
| 金鑰 | 新增／修改，顯示時遮蔽 |
| 系統 | 匯出／匯入、OTA 更新、重開機、恢復出廠、管理密碼 |

- 純 HTML/CSS/JS、不用框架，gzip 後目標 < 60 KB。
- 多語系：繁中、英文。
- mDNS：`http://matrixbox.local`。

## 6. 第一次設定與按鈕

1. 沒有 Wi-Fi 設定 → 顯示 `SETUP`，開熱點 `MatrixBox-XXXX`，手機連上自動彈出設定頁（captive portal）。
2. 連上後捲動顯示 IP 一次。
3. 也可以在瀏覽器燒錄頁直接設定 Wi-Fi（Improv Serial）。

GPIO0 按鈕：
- 短按：下一張卡片。
- 長按 2 秒：顯示 IP。
- 長按 10 秒：清除 Wi-Fi，回到步驟 1。

## 7. HTTP API（v0.1）

| 方法 | 路徑 | 用途 |
|---|---|---|
| GET/PUT | `/api/config` | 硬體、時間、亮度設定 |
| GET/PUT | `/api/cards` | 整份卡片清單 |
| POST | `/api/cards/{id}/preview` | 立即顯示某卡 |
| POST | `/api/cards/test` | 試抓一張 json 卡，回傳結果 |
| POST | `/api/message` | 插播 |
| GET | `/api/state` | 目前卡片、IP、heap、各卡最後抓取結果 |
| PUT | `/api/secrets/{name}` | 設定金鑰（不提供讀回明文） |
| POST | `/update` | OTA |

- **安全**：第一次設定時要求自訂管理密碼，**沒有預設密碼**（不學 nick/nick）。寫入類 API 與 OTA 需要密碼；`/api/message` 可另設一組推播 token，方便腳本使用。

## 8. ESP8266 記憶體預算

- 可用 heap 約 40 KB；HTTPS（BearSSL）一次只開一條連線，緩衝設 512 B／4 KB。
- JSON 用 ArduinoJson **filter** 只解析 `path` 需要的欄位，邊下載邊解析，不整包讀進記憶體；回應上限 64 KB（可調）。
- 卡片上限：ESP8266 24 張、ESP32 64 張。
- 抓取依序排隊，同一時間只抓一張。

## 9. 開發與發布

- **PlatformIO** 為主（`esp8266`、`esp32`、`esp32c3` 三個 env），也附 Arduino IDE 編譯說明。
- 函式庫（授權）：MD_Parola＋MD_MAX72XX（LGPL-2.1）、ArduinoJson（MIT）、ESPAsyncWebServer（LGPL-3.0）、WiFiManager 或自寫 captive portal（MIT）。LGPL 函式庫以原樣連結使用，專案本身 MIT。
- GitHub Actions 自動編譯 `.bin`，發布到 Releases；GitHub Pages 放瀏覽器燒錄頁。
- 文件：README（中／英）、硬體接線圖、卡片範本集（`templates/`）。
- 論壇：完成 v0.1 後寫一篇實作文章（參考硬體實拍＋範本示範）。

## 10. 之後的版本

| 版本 | 內容 |
|---|---|
| v0.2 | Home Assistant 自動探索、8×8 圖示（卡片可帶圖示）、YouTube 訂閱數卡、轉接器程式（NAS／Orange Pi 代抓大型 API） |
| v0.3 | 16 px 高面板（2 排 MAX7219 = 64×16）＋中文字型（只內建常用字，其餘由轉接器渲染成點陣推送） |
| v0.4 | HUB75 全彩面板、BLE 設定 Wi-Fi（ESP32） |

## 11. 待你確認

1. 卡片類型與欄位（§4）夠不夠用？有沒有你一定要的？
2. 網頁 App 的頁面（§5）。下一步我會畫手機畫面草圖給你看。
3. GitHub 帳號用哪一個（個人或 DigiLand 組織）？
4. v0.1 是否同時支援 ESP32，還是先只做 ESP8266（你的參考硬體）讓第一版快一點？
