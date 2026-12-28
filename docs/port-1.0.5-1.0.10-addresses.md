# upstream 1.0.5–1.0.10 v121 地址移植研究

方法：以 `TMSv121.i64` 的 PDB 命名（`port121/v121_names.json`）依「類別::函式名」找函式起點；站點（函式內 patch 位置）以 v113 函式前後指令的 context pattern（wildcard rel32 與絕對位址）搜尋 v121 segment，再用所屬函式名驗證；找不到唯一命中者，改以函式起點 pattern 找 v121 對應函式後人工對齊指令。工具：`D:\IDA\addrfind.py`。

已知可重用的 v121 全域（本地既有 `kAddresses121` 表）：

| 全域 | TMS113 | TMS121 | 出處 |
|---|---|---|---|
| PcCreateObject | 0x00BF5ED0 | 0x00DA9E10 | DamageSkin.cpp |
| g_gr (IWzGr2D) | 0x00BF66FC | 0x00DAAA78 | DamageSkin/SkillEffect.cpp |
| CConfig singleton | 0x00BF16EC | 0x00DA4018 | DamageNumber.cpp |
| CUserLocal singleton | 0x00BF16E8 | 0x00DA4014 | DamageNumber.cpp |
| CWvsContext singleton | 0x00BED280 | 0x00D9FB50 | DamageNumber.cpp |
| CSkillInfo singleton | 0x00BED244 | 0x00D9FB58 | DamageNumber.cpp |
| CSkillInfo::GetSkillLevel | 0x0076B36D | 0x00828817 | DamageNumber.cpp |
| ZXString<char>::Format | 0x004469F4 | 0x00450072 | DamageCap.cpp |

已確認的函式名對照（節錄，TMS121）：

- `CSkillInfo::GetSkill` 0x008230E3、`GetSkillRoot` 0x00823098、`LoadSkill` 0x008236BB、`CheckConsumeForActiveSkill` 0x0082BE05、`GetSkillLevelData(SKILLENTRY::GetLevelData)` 0x00827CC1
- `CUserLocal::DoActiveSkill` 0x00AD933A、`IsImmovable` 0x00ACF77B
- `CLife::MakeNameTag` 0x006ACF1A（站點 0x0062DA42 對應約 0x006AD8B0/0x006AD93A）
- `CTemporaryStatView::Hide` 0x00893CEB、`Show` 0x00893B6A
- `CItemMakerInfo::Load_ItemMakeInfo` 0x006A0B64
- `get_gender_from_id` 0x004708D3、`CCSWnd_List::GetCommodityGender` 0x004E8905、`CItemInfo::IsCashItem(id)` 0x00685C6D
- `CWvsContext::GetSkillLevelUpState` 0x00B9B764、`SendEngagementRequest` 0x00BA1F32
- `CUtilDlgEx::GetCTHeight_Max` 0x00B21033、`CCtrlScrollBar::DoPrevNext` 0x005089C6
- `CUISkill::SetSkillRootList` 0x009E82D9、`CAvatar::GetOneTimeAction` 0x0045DB68
- `CInPacket::Decode1` 0x00406D64

各功能移植時逐批補上站點與偏移，並在該批 commit 前以 byte 核對（CheckClient）驗證。

## 本地已完成、僅需驗證（1.0.5-05/11/12）

- DoubleJump 的 DirectInput 未初始化欄位修正：本地 `InputSource/IsDeviceRepeated`（ per-version 偏移）已實作。
- ErrorLog 斷線記錄：本地已有 `HookConnection`/`OnConnecting`/`OnReceive`。
- MemorySaver HookFiles 時機：本地 113 走第二次 GetStartupInfoA、121 走 CreateMutexA 延遲，已對齊 patch 意圖。

## Phase 4/5 補充

- MaxLevel121 站點多數由 MaxHp121 的同函式對照 + call 目標過濾得到（Decode/DecodeChangeStat/OnStatChanged/CUIStat/BasicStat::SetFrom/CUICharDetail/OnCharacterInfo）。
- LongValue121：PCOM121 dump（教學小程式載入後傾記憶體）顯示值讀取已重組（型別化讀取走 vtable、壓縮 int 內聯於 sub_7004/sub_6D38），無 verified RVA，121 停用。
- NewAction121：ACTIONINFO 大小 0x904、槽位陣列與表引用皆不同，121 停用。
- NewSkill121：LoadSkillRoot 為 sub_8231C1（skip jumps 0x82348F/0x82354A），per-level LoadLevelData 在 121 內聯於 CSkillInfo::LoadLevelData，說明展開停用；SKILLENTRY levels 偏移 121 為 0x68。
- AutoSkill121：CUISkill scrollbar 0x9C4（visible 0x9F0、skills 0x9F8 由間距與建構子確認），cooldowns map 0x3BA4，icons view 0x33BC；IsFlying（改走 VecCtrl vtable[2]）、town 0x16C、prepared 0x3680、modal 全域 0xD9FB94、SequencedKeyMan 0xDA4274/+0x3C、cooltime 0x214/0x21C 皆已用 TMSv113_named 對照 113 語義後定位（見 auto-skill.md）。
- 版本號：最終一次跳至 1.0.10；隨附 Hook.ini 維持 AutoUpdate=false。

##前提落差備忘

- CLIENT_OPTIONS（0x7D03）不移植：8 個開關位元改由 Hook.ini 決定（規格見 commit 記錄與 README）。
- 若伺服器送出 0x7D03，客戶端因未知封包而忽略，不影響遊戲。
