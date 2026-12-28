# 新版技能（NewSkill）

伺服器主把新版技能圖檔加入 Skill.wz 後，客戶端可讀取與顯示：不是技能的圖檔（如 Recipe_9200）會跳過、讀不到的技能只跳過該技能；新版以 `common` 公式取代每級數值，依等級計算，說明文字也展開公式；技能窗顯示新職業分頁（含 433/434）。`Hook/NewSkill.cpp` + `Hook/SkillFormula.cpp`（公式解析器，版次無關，Phase 1 先入）。

- 架構：LoadSkillRoot/LoadSkill hook 把 `common` 包成計算屬性（SkillLevels/SkillLevel）換進 SKILLENTRY 的 levels 屬性（偏移 0x58/0x68）；讀不到的技能靠 LoadSkillRoot 內兩處 skip-jump 改到下一個技能（121 站點 0x82348F/0x82354A，continue 目標與 113 同語義對照到 0x8235AD/0x823587）。
- **TMS121 差異**：沒有 per-level 的 LoadLevelData 函式可 hook（121 的 CSkillInfo::LoadLevelData 把整包等級內聯載入），所以 121 的 `common` 技能說明文字維持客戶端原樣（數值仍由計算屬性正確回傳）；113 以 LoadLevelData hook 把說明展開。
- SKILLROOT 列表：get_skill_root_from_job hook 補上新職業的根；tab 圖示編號經 Format call 改向（121 站點在 CUISkill::SetTabItems 內，enabled-tabs 全域初值 121 為 7、113 為 5）。
- 只處理客戶端讀取與顯示；技能效果需在伺服器另行實作。裝備附加技能也會列在新職業自己的初心者分頁。
