# 自動施放技能（AutoSkill）

`Hook.ini` 的 `AutoSkill`（預設開啟）：增益、加速武器、變身和召喚技能在圖示消失（或剩不到 3 秒）時自動補放，技能視窗的這些技能多一個「自動」按鈕（橘色開啟、灰色關閉）。`Hook/AutoSkill.cpp`。

- 依客戶端圖示判斷：圖示消失就施放；沒冷卻時間的技能剩 3 秒開始補。效果被其他玩家/技能取代時不重複施放（ flags 比對），避免互相覆蓋。
- 騎乘、坐下、變身、隱身、執行中技能時暫停；MP/材料不足或冷卻中不施放且不洗聊天窗（CHATLOG_ADD 在自動施放期間被抑制）。
- 每個角色的選擇分開存在玩家電腦的登錄鍵（Preference 的 LoadList/SaveList，依伺服器位址+角色 id 分組），重登保留。
- 按鈕圖示讀一次後快取整場，沒有圖示時不啟用。路徑依序嘗試 `UI/UIWindowNew.img/Skill/BtAuto/`（TMS113 的 UI2.wz）、`UI/UIWindow.img/Stat/BtAuto/`（TMS121 原版 UI.wz，73×35）、`UI/UIWindow.img/Skill/BtAuto/`；可點擊範圍以實際載入圖示的寬高為準。TMS121 的 UI.wz 只有 `Stat/BtAuto`（已由 v121_wz 提取的 UIWindow.img.xml 確認），先前只試 UIWindowNew 路徑會在 121 完全找不到圖示而不啟用。
- TMS121 對應（皆已核對，可用 TMSv113_named 對照 113 語義）：
  - IsFlying：121 沒有 thunk，改走玩家 CVecCtrlUser 的 vtable[2]（IsUserFlying，121 的 0xB541E5，經 DoubleJump 同一檢查驗證）；113 沿用原 thunk（CWvsContext+0x2CA4 物件的 vcall+4）。
  - town：CField 欄位 113 為 +0x14C、121 為 +0x16C（Init 中 bool 欄位序列對齊的第一個）；prepared skill：CUserLocal 0x27A4/0x3680（IsImmovable 內讀取點確認）；modal dialog 全域：113 為 0xBED278、121 為 0xD9FB94（CUniqueModeless 建構子寫入點）；SequencedKeyMan busy：兩版同為 +0x3C（121 singleton 0xDA4274，Update 內 cmp 確認）。
  - SKILLLEVELDATA cooltime：113 為 0x1BC/0x1C4、121 為 0x214/0x21C（per-level 載入函式的指令序列對齊，相似度 92%）。
  - 技能視窗：121 有兩個視窗類別，`CUISkill`（vtable 0xCB7F90）與 `CUISkillEx`（vtable 0xCB80B0，`UI_Open` 依視窗編號建立其中之一，Ex 的 Draw 不呼叫基底 Draw）；兩者都掛 hook，Ex 的 skills 陣列在 +0xA00（基底為 +0x9F8），scrollbar 同為 +0x9C4，以 vptr 分辨。Ex 的版面是 2 欄×2 列（`CUISkillEx::Draw`：nLeft 45/170、nTop 237/277），scrollbar 以列為單位，cell 索引 = 2×scroll + 2×row + col，按鈕位置（41/166, 216/256）與點擊範圍依此換算；基底 `CUISkill` 為單欄 4 列。121 預設技能視窗（K 鍵，`UI_Open` case 33）為 Ex。
  - CWvsContext 欄位：`m_pCharacterData` 為 ZRef，指標在 +0x209C（`CWvsContext::GetCharacterData` 指令 `mov eax,[ecx+209Ch]` 確認）；`m_basicStat`/`m_secondaryStat` 為內嵌結構，分別在 +0x20A0/+0x2118。先前以 113 偏移統一位移 +0x14 推得 0x2098/0x209C/0x2114，會讀到 ZRef 的 refcount，`GetLevel` 永遠查不到等級，是 121 按鈕不出現的主因之一。Debug 版在 Draw 時印前兩次診斷（`AutoSkill draw ex=...` 與每 cell 的 id/suitable/level）；已啟用技能時 `Update` 每 2 秒印一次未施放原因（due/town/free/level/icon/cool/cd/consume），每次呼叫 `DoActiveSkill` 印 `cast id/ret`，用於區分是判斷攔截還是客戶端拒絕。
  - cooldown 查詢在 121 改為自行走 ZMap（buckets/count 布局兩版相同，hash 函式 121 為 0xC0D264）；
  - DoActiveSkill 兩版同為 ret 0xC（3 個堆疊參數）；CheckConsume 在 121 多兩個 int* 參數（ret 0x18，客戶端呼叫端傳 push 0/push 0），113 為 ret 0x10，兩版以兩個不同簽名的函式指標分開呼叫，避免堆疊失衡。
- `bEnabled` 由 Hook.ini 在啟動時設定一次（upstream 原設計為伺服器封包 CLIENT_OPTIONS bit7，本 fork 改 ini，見 Phase 1）。
