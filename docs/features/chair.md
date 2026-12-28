# 椅子（Chair）

支援新版椅子的兩種型態：`info/bodyRelMove` 位移椅子、`info/tamingMob` 騎乘椅子。`Hook/Chair.cpp`、`Hook/ItemPath.cpp`。

- TMS113 只認得 190/193 類坐騎，所以騎乘椅子用替身編號 1936000 起（對應 1983xxx/1984xxx），讀圖時在 `get_equip_data_path` 的 mount-kind 切換點換回真正編號；該切換點與 AvatarPath 修改的 face/hair 切換點不同，不衝突，但兩者都改這支函式，掛載順序無依賴。
- 替身坐騎只有 `sit` 動作，`LoadTamingMobAction` 對替身編號改走 `load_tamingmob_action(39, ...)`。TMS113 是 `__stdcall` 回傳 int，TMS121 是 `__thiscall` 無回傳，兩版各一份 hook（`LoadTamingMobAction_Hook121` 為 `__fastcall` 模型，ecx=this、其餘在堆疊）。
- 位移椅子在 `CUser::SetActivePortableChair` 後與 `CAvatar::Update` 每影格把身體移到 `bodyRelMove` 位置；CAvatar 偏移雙版不同：riding vehicle 0x2E4/0x378、body origin 0xE0C/0x15D8、flip layer 0xE28/0x15F4，delayed-load 旗標 0x390/0x43C，avatar 在 CUser 內偏移兩版同為 0x88。
- TMS121 的 mount-kind 切換在 `get_equip_data_path` 0x676C2D（cmp eax,190 開頭，5 bytes），替身改寫後跳 0x676C7F（TamingMob 路徑）；原 190 分支跳 0x676CA9。
- 椅子圖檔以 ItemPath 規則找（新版分割 img），不需要合併回 0301.img；但道具本身在伺服器端也要能以同規則找到（伺服器 `getItemData` 同步）。
