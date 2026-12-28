# Detail window

`StatWindow` widens the detail window of the stat window and writes the numbers there with Chinese units from 10,000 on. It works on TMS113 and TMS121.

- The wide background is `UIWindowNew.img/Stat/backgrnd2` in `UI2.wz`. Without it the window keeps the original picture and size. The size of the window is the size of the picture, and the button that hides it keeps its distance from the right edge. Text and border must stay where they are in the picture: text at x 77, border 3 pixels wide.
- On TMS121 the background is set inside `CUIStatDetail::PreCreateWnd` by `sub_B6C1BC` (`CWnd::SetBackgrnd`), which stores the canvas at `CWnd + 0x78` (TMS113 uses `CWnd + 0x60`), and the constructor calls `CWnd::CreateWnd` directly. `WidenDetail` selects all addresses by `ClientVersion`: TMS121 uses size code `0xA0471D`, CreateWnd call `0xA04747`, background call `0xA01C9D` to `0xB6C1BC`, and hide button code `0xA01D66`.
- The picture is loaded when the window is opened for the first time and kept for the session.
- Every row except the attack is written in two places, with and without a bonus (`kRows`). Speed and jump are percentages far below 10,000 and stay as they are.
- Only the calls in the detail window are replaced. The same numbers are calculated at `0x0071E98C` for a window that compares two players, which stays as it was.
- A lower part keeps its zeros: 40,022 without them looks like the beginning of a longer number that was cut off.
- The client measures the text with its own font (Tahoma, a digit is 7 pixels wide). What doesn't fit loses the spaces, then every digit after the fourth.
- The highest number shown is the damage cap (`kRangeLimits` in `DamageCap`), but never more than a 32-bit integer. `AttackLimit` makes it stop there.
