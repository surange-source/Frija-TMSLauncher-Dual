#  Buff 倒數（BuffTime）

增益圖示剩 60 秒時，中間出現黃色黑框粗體數字，每秒更新；數字跟圖示移動，進商城/拍賣時隱藏。`Hook/BuffTime.cpp`，由 `Config::IsShowBuffTime`（編譯時常數，預設開啟）控制。

- 時間直接用客戶端圖示的剩餘毫秒，不另外計時；每個數字只畫一次後快取。
- TEMPORARY_STAT 偏移：id 0x20 兩版相同；layer 0x28/0x2C、noShadow 0x34/0x38、timeLeft 0x38/0x3C（121 在 +0x28 多了 sToolTip，之後欄位全數位移一格；layer 與 timeLeft 由 121 `SetLeft` 指令的 `[ebx+2Ch]`/`[ebx+3Ch]` 確認）。先前誤以為 layer 兩版同為 0x28，121 會把字串指標當圖示 layer，數字永遠畫不出來。
- 戰艦圖示代表耐久度、`noShadow` 道具原本就不顯示時間，兩者都不加數字。
- 數字寫在程式裡，不需要額外 WZ 檔；伺服器不用更新。
- Debug 版在建立數字 canvas 與插入圖層失敗時印出各步驟 HRESULT（`BuffTime canvas object/create/clear/draw`、`BuffTime clear raw/lock/vt`、`BuffTime show insert/move`），供區分 121 的 PCOM 差異（canvas/layer 的 vtable 順序已與命名版 IDB 核對相同，問題在呼叫結果而非索引）。另：`PcCreateObject` 全域指標可能在 Hook 時尚未填寫（PCOM 初始化較晚），故每次建立數字時重新讀取（DamageSkin 同模式）；先前在 Hook 時快取的 null 會使所有數字建立靜默失敗、只剩 Unable 一行而無分步記錄。
