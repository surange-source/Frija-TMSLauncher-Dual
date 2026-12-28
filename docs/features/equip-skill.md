# 裝備附加技能（EquipSkill）

伺服器以封包 0x7D05 告知穿戴裝備給的技能，技能窗在「初心者」分頁顯示（可拖到快捷鍵欄）；自己的職業技能若已有分頁只補在初心者頁，不重複列出。`Hook/EquipSkill.cpp`。

- 封包經 DamageCap 的 ProcessPacket hook 派發至 `EquipSkill::OnPacket`。
- CUISkill 偏移雙版不同：tabRoots 0x3E0/0x9B4、tab 0x3E8/0x9BC（由 121 的 GetSkillRootVisible 讀取點確認）；CCtrlTab 目前分頁偏移兩版同為 0x3C。
- 技能等級上限檢查改回傳 -1，避免點數加到看不見的技能。
- 需要新版 Frija-v113 的 EQUIP_SKILLS 封包；沒有封包時技能清單為空，行為與原版相同。
