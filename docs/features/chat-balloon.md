# 聊天泡泡（ChatBalloon）

新版聊天泡泡（如 01115254）箭頭/頭飾與邊框不等寬時，v113 會留縫。`Hook/ChatBalloon.cpp` 在畫泡泡的函式算尺寸時介入（Size hook 讀 ebp 區域變數），並攔截 5 處 tile Copy 改由自己重畫上下邊與左右邊。

- TMS121 的畫泡泡函式是 `CChatBalloon::CreateCanvas`（0x4A4850），tile Copy 站點與 113 同順序（slot +0x80 相同）。
- ebp 變數偏移兩版不同，以指令序列對齊得到（121：n -0x38、ne -0x20、c -0x70、e -0x48、s -0x44、se -0x24、head -0x68、arrow -0x3C、left -0x64、top -0x4C、tileWidth -0x84、tileCount -0x30、middle -0x98、rowHeight -0x6C、rowCount -0xB4），Size_Hook 依版分兩份。
- 只有在新版佈局條件（head 較寬、arrow 窄 1px、ne 原點 -1 等）成立時才接管；舊泡泡原樣。
