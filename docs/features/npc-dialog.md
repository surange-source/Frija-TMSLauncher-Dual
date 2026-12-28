# NPC 對話框（NpcDialog）

`Hook/NpcDialog.cpp`：對話文字區上限由固定 240px 改為畫面高度的 `Config::NpcDialogHeight`%（預設 75，0 維持原上限），滾輪每格捲動由 8px 改為 `Config::NpcDialogWheel`（預設 64，0 維持原值）。

- 高度：hook `CUtilDlgEx::GetCTHeight_Max`，只改回傳 240 的類型；`Layout_GEN` 的 frame 高度（86）兩版相同。
- TMS121 的 GetCTHeight_Max 型別偏移在 [ecx+0x8C]（113 為 +0x74），jump table 與 240 分支位置不同，byte 核對分版。
- 滾輪：hook `CCtrlScrollBar::OnMouseWheel` 內的 DoPrevNext call，只放大步數給 parent 為 CUtilDlgEx 的捲軸（vtable index 7 兩版相同；121 vtable 0xCB9AE8）；CCtrlWnd parent 偏移兩版同為 0x24。
- 分辨率以 `Resolution::GetWindowAreaHeight()` 動態讀取，改解析度後立即反映。
