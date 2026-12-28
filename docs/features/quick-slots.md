# Quick slots

`QuickSlot` places the quick slots next to the status bar if the screen is at least `kDockMinWidth` (1280) wide. It works on TMS113 and TMS121. Narrower screens, login and cash shop keep the original look, except for the empty frame below.

- All addresses and offsets are selected by `ClientVersion` (`kAddresses113` and `kAddresses121` in `QuickSlot.cpp`). An unknown version falls back to the TMS113 table and fails `CheckCode()`.
- TMS121 addresses and offsets: singletons `CConfig` `0x00DA4018`, `CUIScreenMsg` `0x00DA6C40`; `CConfig` shown flag `0x5C`; `CUIStatusBar` quickslot layer `0x14E0`, box layer `0x14EC`, blink layers `0x14F8`, shown flag `0x152C`; slot position table `0x00D988E8` (values are the same as TMS113); button object pointers equip `0x12E4`, inventory `0x12EC`, stats `0x12F4`, skill `0x12FC`, keyboard `0x12CC`, toggle `0x12D4` (each is its `ZRef`'s object pointer, like TMS113; the keyboard button is the one created at (738, 515) with id 1005, not the key-config button at (741, 543)). Functions: `GetShortCutIndexByPos` `0x00A20E62` (ignores `ecx`, takes the two stack arguments), `HitTest` `0x00A20D4E`, `ToggleQuickSlot` `0x00A219C3` (the `m_bShowSlide` flip that also writes `CConfig + 0x5C`), blink add-immediate at `0x00A22870`, screen-message offset bytes at `0x009D3D6A` and `0x009D3EC7`, layer `GetCanvas` thunk `0x0042B7E6`, `CWnd::InvalidateRect` `0x00B6BBD7`, `CUIScreenMsg::AdjustPosition` `0x009D3D41`.

- The width that counts is `GetUiWidth`, so 2K (1280) and 4K (1920) dock as well.
- `AdjustPosition` sets everything that differs between the two looks. `Resolution` calls it after the status bar is created and after every size change.
- The art is never changed. Its white frame touches the status bar and the bottom of the screen, so it is 8 pixels higher than the bar, and the 2 rows of shadow below it are outside of the screen. Don't cut it to the height of the bar.
- The status bar window is only 800 pixels wide. `HitTest_Hook` adds the area on its right, otherwise the quick slots get no mouse and no drag and drop.
- While docked, `bShown` (+0x970 on TMS113, +0x152C on TMS121) stays 1, because the client refuses to drop on hidden quick slots. Only `HitTest_Hook` hides them for the client, at the old place. The player's choice stays in `CConfig` (+0x58 on TMS113, +0x5C on TMS121).
- The messages at the lower right (`CUIScreenMsg`) are 78 pixels higher above shown quick slots. While docked it is 9, which is the same distance to the frame.
- The button that hides the quick slots is moved out of the window. Making it invisible isn't enough: the client still finds it under the mouse, and it would cover the keyboard button.
- `UI/StatusBar.img/base/box` is two frames in one picture. Nothing uses the right one and the equip button covers only a part of it, so `EraseEmptyFrame` erases it at every screen size. The left one holds the memo icon. A double click at x 0x262-0x282 of the bar still opens the received memos, in the client's own code.
- In `DrawRectangle` only the color `0x00FFFFFF` erases. Every other color is blended, so alpha 0 changes nothing.
