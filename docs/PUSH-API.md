# MatrixBox 推播 API（給腳本與 AI 助理）

這份文件說明如何讓程式、腳本或 AI 助理在 MatrixBox 點陣顯示器上**插播一則訊息**。
照著做只需要兩樣東西：時鐘的位址、一組推播 token。

## 1. 先決條件

| 項目 | 說明 |
|---|---|
| 位址 | 時鐘的區網 IP（按住按鍵 2 秒，時鐘會顯示 IP），或 `http://matrixbox.local`。**腳本和 AI 助理建議直接用 IP**：有些電腦（實測 macOS 的 curl）解析 `.local` 會卡住。呼叫端必須和時鐘在**同一個區網**；從外網推播請看第 6 節 MQTT。 |
| 推播 token | 在手機網頁「系統 → 推播 token」產生。只能推播，不能改設定。**不要用管理密碼。** |

token 要放在呼叫端的設定或環境變數（例如 `MATRIXBOX_TOKEN`），不要寫進程式碼或對話。

## 2. 送出訊息

### GET（最簡單）

```
GET http://matrixbox.local/api/message?token=<TOKEN>&text=Hello
```

### POST（建議，文字不必做 URL 編碼）

```
POST http://matrixbox.local/api/message
Content-Type: application/json

{"token": "<TOKEN>", "text": "Meeting 10:30", "priority": "high", "effect": "blink", "repeat": 2, "hold": 5}
```

### 參數

| 欄位 | 必填 | 值 | 說明 |
|---|---|---|---|
| `token` | 是 | 字串 | 推播 token |
| `text` | 是 | 字串，最多約 190 bytes | 要顯示的文字，見第 3 節 |
| `priority` | 否 | `high`／省略 | `high`：立刻打斷目前畫面。省略：等目前這張卡播完再顯示 |
| `effect` | 否 | `blink`／省略 | `blink`：閃爍，用在需要注意的訊息 |
| `repeat` | 否 | 1–50，預設 1 | 播幾次 |
| `hold` | 否 | 0–60 秒，預設不指定 | 停留秒數。放得下一個畫面（約 5 個字元）時靜止顯示這麼久；太長時先停在開頭這麼久，再捲完其餘部分。不指定時，短字串停約 2.5 秒、長字串直接捲過。 |

其他欄位會被忽略（回應仍是 `ok`），請只用上表的欄位。GET 時數字也用網址參數傳，例如 `&repeat=2&hold=5`。

### 回應

| HTTP | 內容 | 意思 |
|---|---|---|
| 200 | `{"ok":true}` | 已排入佇列 |
| 400 | `{"ok":false,"error":"text required"}` | 沒有 `text` |
| 401 | — | token 錯誤或沒給 |

收到 200 只代表排進佇列，不代表已經顯示完。

## 3. 文字限制（重要）

- **只能顯示英文、數字和常見符號（ASCII）。** 中文、日文、emoji 會變成亂碼，請改寫成英文或數字。
- 畫面寬 32 點，大約只看得到 **5 個字元**（圖示也算一個），更長會自動由右往左捲動。想讓訊息停著給人看：寫 5 個字元以內並加 `hold`，例如 `{"text": "{icon:heart}Boss", "hold": 10}`。長訊息建議 20 個字元以內。
- 可以插入圖示：`{icon:heart}` ♥、`{icon:bell}` 鈴、`{icon:drop}` 水滴、`{icon:deg}` °、`{icon:up}` ↑、`{icon:down}` ↓、`{icon:btc}` ₿。
  例：`{"text": "{icon:bell} Pick up kids 16:30"}`
- 佇列最多 8 則，滿了會丟掉最舊的一則。

## 4. 範例

curl：

```bash
curl -s -X POST http://matrixbox.local/api/message \
  -H "Content-Type: application/json" \
  -d "{\"token\":\"$MATRIXBOX_TOKEN\",\"text\":\"{icon:bell} Build OK\"}"
```

Python：

```python
import json, os, urllib.request

def matrixbox_say(text, urgent=False, repeat=1, hold=None, host="http://192.168.1.50"):  # 換成時鐘的 IP
    body = {"token": os.environ["MATRIXBOX_TOKEN"], "text": text, "repeat": repeat}
    if hold:
        body["hold"] = hold
    if urgent:
        body.update(priority="high", effect="blink")
    req = urllib.request.Request(host + "/api/message", data=json.dumps(body).encode(),
                                 headers={"Content-Type": "application/json"}, method="POST")
    with urllib.request.urlopen(req, timeout=5) as r:
        return json.load(r)

matrixbox_say("Rain at 15:00")
matrixbox_say("{icon:bell}Rain", hold=10)   # 短字串靜止 10 秒
```

## 5. 給 AI 助理的使用守則

- 用一句短英文講重點，例如 `Rain 15:00`、`Mail from Bob`、`Server down`。要讓人一眼看到，就縮到 5 個字元以內再加 `hold`。
- `priority: high` 加 `effect: blink` 只用在真的需要馬上注意的事，一般通知不要加。
- 同一件事不要重複送；一般通知間隔至少 1 分鐘。
- 失敗（401、連不上）時回報給使用者，不要一直重試。

## 6. 從外網推播：MQTT

時鐘設定了 MQTT broker，並在「系統 → MQTT」開啟自己的 topic 時，會訂閱：

```
matrixbox/<時鐘名稱>/message
```

payload 和 POST 的 JSON 相同，但**不需要 token**（由 broker 的帳號權限控管）；也可以直接送純文字，例如 `Door open`：

```json
{"text": "Door open", "priority": "high", "effect": "blink", "repeat": 3}
```

呼叫端只要能發佈到這個 topic 就能推播，不必在路由器開 port。broker 要設 ACL，只讓需要的帳號發佈。
