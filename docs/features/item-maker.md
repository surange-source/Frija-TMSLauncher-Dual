# 製造配方（ItemMaker）

伺服器以封包 0x7D06 送出與 WZ 不同的配方（修改/新增/停用），製造視窗重新開啟即更新，不用重新登入；伺服器沒改任何配方時客戶端維持原樣。`Hook/ItemMaker.cpp`。

- 封包經 DamageCap 的 ProcessPacket hook 派發；多包依總數串接，全部到齊且與目前套用內容不同才的 `Apply()`（清map後以 RegisterTargetItem hook 重放 ItemMake.img 並套用覆寫）。
- 停用的配方改掛到不存在的職業 (0x100)，避免開啟中的視窗查不到而當機。
- 樣板函式雙版對照：ZMap/ZList 的 GetAt/Insert/RemoveAll、ZRef Alloc/ReleaseRaw、ZList AddTail（long 與 QUEST_CONDITION/RECIPE_INFO/RANDOM_REWARD_INFO 三種元素）。
- ZList<long> vtable：113 為 0xB15D60、121 為 0xCAAE38（由 121 的 ZList<long> 建構子確認）。
- 需要新版 Frija-v113 管理面板的「強化合成」設定（封包 0x7D06）。
