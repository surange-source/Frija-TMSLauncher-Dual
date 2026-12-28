# 新技能施放（SkillCast）

不認識的技能依 `info/type` 當一般的攻擊（近戰/射擊依武器）、魔法攻擊、增益、群體增益、減益或召喚施放。`Hook/SkillCast.cpp` 在 `CUserLocal::DoActiveSkill` 的結果檢查（cmp [ebp+8],0）與未使用結尾之間改道，未知技能跳到對應分類的派發點。

- TMS121 的派發點是呼叫 `DoActiveSkill_*` helper 前的 push 序列（Melee/Magic/Shoot/Summon 各一處，Buff 與群體增益在 121 共用同一個 StatChange 呼叫）；減益目標是 push 4 後跳入 StatChange 的站點（0xADB42D）。
- 121 有一處 failed jump 是短跳（rel8，無法改指 trampoline），保留原樣：已知技能在該檢查失敗時會經 Unknown_Hook 再次派發（直接跳過檢查點，不會迴圈）。
- 分類在技能載入時由 NewSkill 的 LoadSkill hook 呼叫 `SkillCast::Add` 登記（info/type 與 magicDamage/massSpell）。
