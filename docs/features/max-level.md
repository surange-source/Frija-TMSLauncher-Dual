# 等級上限（MaxLevel）

等級提高到 999：客戶端經驗值表只到 199 級，200 級以上經驗條算錯（文字停 99.98%、經驗條畫出畫面）。`Hook/MaxLevel.cpp` 把經驗上限比較改為 199，並讓等級以 16 位元存（低位元組進原欄位，進位以固定步長加進 checksum），伺服器在封包尾巴送真實等級（`LevelTail`，mark 0xC84C564C；changed-stats 包中排在 MaxHp 尾巴之前）。

- 欄位在 GW_CharacterStat 的 0x35（兩版相同，121 的 GetLevel 函式 0xA1A544 可見 +0x35/+0x37）。
- 16 個 call 站點與 17 處 8 位元使用的 patch 依序對映（Decode/DecodeChangeStat 與 MaxHp 的 HP 站點同函式；changed-stats 在 CWvsContext::OnStatChanged）。
- 較多數的等級讀取只用來跟需求比較，255 即代表更高，不需改；只有顯示與經驗計算的站點改讀完整值。
- 伺服器端需新版 Frija 的 `tms.MaxLevel` 與 LevelTail；未送尾巴的伺服器行為與原版相同（255 封頂）。
