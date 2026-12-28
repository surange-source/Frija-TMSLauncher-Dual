# 名牌（NameTag）

新版的動態名牌（如 01115968）圖檔放在 0/1/2 動畫裡，畫不同寬度時換幀；v113 只畫替用的靜態 w/c/e，所以名牌寬度不對。`Hook/NameTag.cpp` 在 `CLife::MakeNameTag` 把名牌畫完後，把完成幀換進圖層。

- 靠三處 call 改向（右端 Copy、DrawText、InsertCanvas）與 MakeNameTag 本體 hook；站點在兩版同順序（copy 第 3 處、DrawText 第 1 處）。
- `CLife` 的圖層陣列偏移兩版同為 0x7C（121 的 lea 核對可見）。
- 字型與寫好的名字從 DrawText hook 取得；幀圖快取在 session 內不釋放（同 DamageSkin 的理由）。
- 勳章/公會名牌不換幀，只調整下方圖層位置（bottomoffset）。
