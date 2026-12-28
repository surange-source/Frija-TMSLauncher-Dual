# 同性結婚（SameSexMarriage）

`Hook.ini` 的 `SameSexMarriage`（預設 true）：女性也可用訂婚戒指盒求婚，兩個女性角色可以結婚。

- `CWvsContext::SendEngagementRequest` 開頭以 [ebx+disp]（m_nGender，113 為 0x2024、121 為 0x2028）比較 esi，非男性直接返回；開啟時把其後的 jne 改為 nop，關閉時還原。兩版 jne 的 rel32 相同。
- 對方性別與戒指工匠/結婚 NPC 限制由伺服器檢查，不在此範圍。
- `Hook()` 只核對 byte，`Enable()` 在啟動時由 Hook.ini 呼叫一次寫入。
