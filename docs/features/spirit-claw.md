# 無形鏢免消耗（SpiritClawNoConsume）

施放無形鏢（4121006）不需要飛鏢、也不會消耗飛鏢，但玩家路徑仍要求裝備飛鏢類武器（武器類型 47）。`Hook/SpiritClawNoConsume.cpp`，由 `Config::IsSpiritClawNoConsume`（`Hook.ini` 的 `SpiritClawNoConsume`，預設開啟）控制，僅 TMS121。伺服器端要配合：技能封包裡的物品 ID 為 0 時照常套用增益且不扣飛鏢（封包格式不變）。

- 原本的阻擋鏈：`DoActiveSkill_StatChange` 在技能為 4121006 時呼叫 `GetSpiritJavelinItemID`，回傳 0（飛鏢不足的訊息，StringPool 0xD4E）就中止施放；該函數讀技能等級資料的 `bulletConsume`（TMS121 實際偏移 `+0x130`；IDB 型別庫在這一區段的欄位名錯位一格，`+0x130` 被標為 `nBulletCount`、`+0x13C` 被標為 `nBulletConsume`，前者才是 `bulletConsume`、後者是 `mastery`），`<= 0` 直接回 0，再掃描 USE 欄飛鏢總數是否達標。把 WZ 的 `bulletConsume` 改 0 或刪除只會讓門檻變成直接失敗，改 1 也只是變成「至少要有 1 顆」。
- 玩家路徑 patch：呼叫後的 `cmp eax, edi` + `mov [ebp+dwTargetFlag], eax` 共 5 bytes，覆寫為跳到 Hook.dll 配置的 stub。stub 先用用戶端 `get_weapon_type`@0x470897 檢查 `[ebx+0x3AC]`（TMS121 的 `m_nWeaponItemID` 偏移）的武器類型，不是 47 就寫入 0 並跳回原錯誤區塊，行為與原版相同；是 47 就把 `dwTargetFlag` 寫 0 後跳到原本送封包的入口，`SendSkillUseRequest` 對 4121006 的 `Encode4` 因此送出 0。stub 只用 `eax/ecx/edx` 並保持 stack 平衡，兩個跳回點都不依賴 `eax` 的入射值。
- 寵物路徑 patch：`DoActiveSkill_StatChange_ByPet` 開頭已經先做 `IsEquippedCorrectWeaponForSkill`（不碰它），後面的 `GetSpiritJavelinItemID` 結果測試 `jnz` 改成無條件 `jmp`，結果為 0 時直接往下組封包（物品 ID 欄位為 0）並回傳 2，不再走 StringPool 0x1790 的寵物失敗訊息。沒改之前回傳 1 表示未送封包。
- 站點用 TMS121 固定位址（玩家 0xADD313、寵物 0xADDBAB、`get_weapon_type` 0x470897），寫入前逐一比對原始 bytes，任一不符就整批放棄（`DEBUG` 指名站點），避免一半生效；不用 AOB 掃描定位（掃描結果的偏移曾經數錯一格）。stub 記憶體常駐不釋放。
- 不改 WZ、不改解析器：`bulletConsume` 還被其他射擊技能的背包需求量檢查使用，全域改動會波及它們。
- 不用 SHOOK 包 `GetSpiritJavelinItemID`：回傳值會被當成物品 ID 寫進封包，哨兵值可能被伺服器誤判成某個物品；寵物路徑的封包在函數內自己組裝，還要再多一個 hook 才能改值。
