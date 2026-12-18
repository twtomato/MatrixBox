# MatrixBox 進度

> 公開的開發紀錄。含私人環境細節（實際 broker、裝置、IP、本機路徑）的完整筆記另存在 `_backup/NEXT-private.md`（gitignore，不進 repo）。

## 2026-12-15

### 起源與決定
- 起源：一組市售 ESP8266 點陣時鐘套件（ESP-12＋4×MAX7219 32×8＋DS3231），原本自己寫的 BTC 時鐘程式因為 API 停用、金鑰失效，只剩時間能顯示。
- 目標使用者 = 創客；開源（MIT），GitHub＋數位天堂論壇；名稱 MatrixBox；不使用原套件韌體（GPL）的程式碼。
- 卡片播放清單＋通用 JSON 資料源＋推播 API＋裝置上的手機網頁；金鑰與設定分開存，範本可以分享。
- MQTT 從 v0.2 提前到 v0.1：mqtt 卡片＋事件規則（SPEC §4.5）。
- v0.1 同時支援 ESP8266 與 ESP32／ESP32-C3。手機畫面草圖 `docs/mockup/`。

### 實機測試（參考套件，ESP8266）
- 燒錄：USB 要手動進下載模式（按住 SW2/GPIO0 → 按放 SW1/RST → 放 SW2）；之後用網頁 OTA `/update`。
- 已確認：方向 7（ICStation）正確、NTP 時間、DS3231 溫度、日期卡、小字＋圖示、緊急訊息插播、按鍵（短按換卡、按住 2 秒顯示 IP；10 秒重設未測）。
- HTTP／HTTPS 抓取：ip-api 185 ms、CoinGecko 1.2 s、Open-Meteo 巢狀路徑 3.1 s、OpenWeather 1.2 s。
- MQTT：8883 TLS 連線成功，每 10 秒更新；巢狀 payload（約 650 bytes）用點號路徑取值。欄位不在 payload 時正確顯示 `--`。
- 水銀開關（套件 GPIO16）：翻轉後畫面自動轉 180°；實測擺正時腳位為低電位（預設高電位＝翻轉）。

### 修正紀錄
- 預設卡片載不進來（PROGMEM＋FPSTR → 一般字元陣列）。
- JSON 路徑過濾器建不出巢狀結構（addFilterPath 重寫）。
- HTTPS 記憶體不足：接收緩衝依最大可用區塊選擇，並保留約 8 KB 給網頁伺服器；錯誤訊息附 TLS 錯誤碼。
- **ESP8266 同時只能開一條 TLS**：抓 HTTPS 卡片與套用卡片時暫停 MQTT TLS，完成後重連（實測斷線約 2 秒）。MQTT TLS 緩衝也依可用記憶體調整，`/api/state` 的 `mqtt.error` 顯示失敗原因。
- 時鐘「15:」看起來像「19:」（冒號緊貼數字）：改用 4×7 等寬大數字，冒號兩側留空；「1」底座 3 點。
- ₿ 改成上下各兩條短直線；小字體的 ° 改單點、新增小字 C；水滴縮成小數字高度。天氣預設卡 `{temp:.0f}{icon:deg}C  {hum}%` 一個畫面放得下。
- 網頁檔 OTA 會覆寫整個 LittleFS、清掉設定 → 更新前把 config／cards／secrets 暫存、重開前寫回。
- 舊網頁存檔會蓋掉較新的卡片 → cards.json 加 rev，網頁存檔帶 base，不一致就拒絕（`conflict`）並重新載入。
- 存卡片時偶爾重開（推測記憶體不足 abort）→ 網路端不再重複解析 JSON；`/api/state` 加 `reset`、`resetInfo`、`lastCrash`（當機資訊存 RTC 記憶體）、`minHeap`。壓力測試（同時抓 HTTPS＋存卡片）12 輪沒有重開，最低 heap 8.6 KB。
- 結論：ESP8266＋MQTT TLS 記憶體很緊；要穩定請 MQTT 走區網 1883，或用 ESP32。
- `/api/state`、`/api/test` 的 display 字串：自訂字元（0x80 以上單一位元組）改送成合法 UTF-8（U+0080～U+00FF），網頁再對照成 ♥ ₿ ° 與大數字；之前圖示在網頁上會變成 �。
- v0.1.0 燒錄檔：`scripts/release.py` 產生 full（USB 從 0x0 燒）＋OTA 韌體＋OTA 網頁三種檔與 SHA256SUMS，說明在 `docs/FLASHING.md`。編譯加上 `scripts/strip_paths.py`，把本機路徑從 `__FILE__` 字串拿掉（ESP32 映像原本含建置者的家目錄路徑）。ESP8266 的 OTA 韌體與 OTA 網頁檔已在參考套件實際更新過，正常。
- `hold` 遇到比畫面寬的文字，停留結束後只把畫面上的 32 欄捲出，後半段不見（`HELLO WORLD` + hold 5 → WORLD 沒出現）。改法：停留開始時用正常的左捲進場，速度 0、關閉顯示快轉，直到畫面和「靠左印出的第一個畫面」逐欄相同才停住；停留期間不呼叫 displayAnimate，時間到以 35 ms/格接著捲完同一段文字。2026-12-16 ESP8266 實機 OTA 測試：HELLO 靠左靜止約 5 秒，接著 WORLD 捲入、整段捲出。三個 env 都編譯通過。已 commit fb9a2c4，`scripts/release.py` 重跑。
- 網頁開著時按「測試」或遇到 HTTPS 卡片更新會當機重開（序列埠 `Unhandled C++ exception: OOM`，網頁伺服器在 TLS 抓取期間配置回應失敗）：抓 HTTPS 與 MQTT TLS 連線期間，網頁伺服器以 middleware 直接中止新請求；HTTPS 接收緩衝 16 KB 的門檻提高到最大可用區塊 46000；網頁「測試」送出與輪詢遇錯重試。2026-12-17 ESP8266 實機：修正前 3 輪測試加畫面輪詢當 1 次，修正後 25 輪 0 次；網頁輪詢 10 分鐘無當機。
- 「硬體」頁選預設組合時，方向按鈕的綠框跟著移動。

### 待辦
- ESP32／ESP32-C3 實機測試（目前只確認編譯通過）。
- 事件規則實際觸發測試（需要能發佈到測試 topic 的 broker）。
- 發表前：~~GitHub Release 上傳 `dist/` 的檔案~~（2026-12-16 已發 v0.1.0，12-17 換檔，tag 指向最新修正，10 個檔；撤回：`gh release delete v0.1.0 --cleanup-tag`）、實機照片／影片、手機網頁截圖、公開 repo 前整理 git 歷史。

### AI 助理推播實測（2026-12-16）
- 一個 AI agent 讀了 docs/PUSH-API.md，用推播 token 成功送出 `{icon:heart} Hi Boss`、`♥Boss`。≤5 字元靜止、超過就捲。
- 回饋：①推播沒有停留秒數／捲動速度參數，長字串捲得太快；②不認得的參數（例如 delay）被默默忽略、仍回 ok:true；③macOS 上 `matrixbox.local` ping 得到但 curl 卡住（HTTP 000），改用 IP 才通。
- 已做（12-16）：推播加 `hold`（0–60 秒）。實測（GET 網址參數）：短字串 hold=8 靜止約 7.8 秒、hold=6 約 5.5 秒（輪詢誤差）；長字串「HELLO WORLD」hold=5 → 開頭靜止 5.0 秒再捲完。順便修正 GET 的 `repeat=2` 被當字串而只播 1 次。PUSH-API.md 改建議用 IP。
- 待辦：捲動速度參數；未知參數回警告。

### 擱置：支援 Ulanzi TC001？
- TC001：32×8 WS2812 全彩、ESP32；社群韌體 AWTRIX 3（MIT，主要搭配 Home Assistant／ioBroker／Node-RED）。
- 只做「另一套 TC001 韌體」容易被認為重複造輪子。MatrixBox 的差異：①不需要智慧家庭平台，裝置自己抓 JSON API／訂閱 MQTT；②繁中介面與台灣在地範本；③支援便宜的 ESP8266＋MAX7219 套件。
- 建議：先把 MAX7219 版做好並發表；TC001 等有人要再評估（定位「不用 Home Assistant 的 TC001 韌體」），或在文件推薦已有 TC001 的人用 AWTRIX 3。
- 參考：https://github.com/Hypfer/awtrix3 、https://github.com/rroels/ulanzi_tc001_hardware 、ESPTimeCast（https://github.com/systemsNinja/ESPTimeCast）、matrixclock-esphome。
- 2026-12-19：網頁 App 的「天氣」範本改成 Open-Meteo（免金鑰，和文章範例一致）；OpenWeather 改為第二個範本「天氣（OpenWeather）」。實測 ESP8266 抓 Open-Meteo 約 2.8–3.1 秒、OpenWeather 約 1.3 秒（差在 TLS 握手，與記憶體無關）。dist／Release 尚未更新。
- 2026-12-19：v0.1.2。ESP32-C3 預設腳位改 SDA 5／SCL 10、按鍵 BOOT（GPIO9），避開開機模式腳 2／8／9；網頁 C3 預設組合同步（原本 SCL 與按鍵都用 9）。ESP32／ESP32-C3 預設模組型號改 FC-16（ESP8266 維持 ICStation）。存檔、恢復原廠時檔案不存在就不刪，ESP32 不再印 [E] remove()。ESP32-C3 SuperMini＋FC-16 實測：清空後燒 full.bin，不設定就顯示正確、無 DS3231 照常開機、BOOT 鍵短按／長按正常；原生 USB 自動重開無效，燒完要手按 RST（文件已註明）。
