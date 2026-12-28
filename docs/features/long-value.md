# LONG 值（LongValue）

新版道具資料有些數值存成 LONG（64 位元，VT_I8=20），v113 的 PCOM.dll 不認得這種型別，會讓整張圖檔讀取失敗。`Hook/LongValue.cpp` 把 LONG 當 INT 讀，超出 INT 範圍時取最大/最小值（與伺服器相同）。

- 只改 PCOM.dll 內兩個值讀取函式的 type/int call 站點；以 DLL timestamp 識別版本。
- TMS113 PCOM.dll：timestamp 0x4BB30A44，ReadBytes RVA 0x8A10、ReadInt 0xC0AB。
- **TMS121 停用**：121 的 PCOM.dll（timestamp 0x4C8F465A，磁碟上為加殼映像）值讀取結構已重組（型別化讀取走 archive vtable、壓縮 int 內聯於值讀取函式），尚無 verified RVA，CheckPCOM 在 121 必然失敗、功能自動停用，不影響遊戲。
