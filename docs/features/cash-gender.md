# 點裝不分性別（CashGender）

`Hook.ini` 的 `NoCashGenderLimit`（預設 true）：角色可穿另一個性別的點數裝備，商城也能購買、試穿與送禮。一般裝備仍有性別限制，道具說明與商城圖示不變。

- 兩處 call 改向 hook：`get_gender_from_id` 的 4 個呼叫點（穿裝備、商城試穿、交易 PutItem、IsAbleToEquip；tooltip 的兩處排除）與 `CCSWnd_List::GetCommodityGender` 的 2 個呼叫點（SetPlateNo、WearCommodity；ChangePage 排除）。
- 是否為點裝以 `CItemInfo::IsCashItem` + singleton 判斷（121 singleton 0xD9FB54，緊鄰 CSkillInfo 的 0xD9FB58）。
- 開關未開時 hook 回傳原函式結果，行為與原版相同；Hook 啟動時安裝，`Enable()` 由 Hook.ini 在啟動時呼叫一次。
- 伺服器端的購買/送禮性別檢查不在此範圍。
