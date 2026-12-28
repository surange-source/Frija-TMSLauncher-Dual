# 道具 img 分割路徑（ItemPath）

新版客戶端把道具太多的 img 再依第 5、6 碼拆開（如 `03015.img`、`030150.img`）。`Hook/ItemPath.cpp` 在客戶端找道具資料時，改用碼數最多、且確實有該道具的 img，找不到才用原本的 4 碼 img。

- 修改點：`CItemInfo` 的兩個 getter 格式化路徑的 call（id 在 ebx 與 [ebp+8]，兩版相同），以及椅子 effect/effect2 的 4 處寫死路徑 Format call。
- 寬字串 `ZXString<unsigned short>::Format`：TMS113 0x41715A、TMS121 0x41942F。
- Chair 與 AvatarPath 讀道具資料時共用 `ItemPath::FindImage`。
- 伺服器端 Frija 的 `getItemData`/`getInventoryType` 須採同規則，兩邊一起更新。
