# Left-aligned UI

`LeftAlignedUI` in `Hook.ini` (`true` by default, TMS113 and TMS121) keeps the status bar, every `CUIFadeYesNo` dialog,
`CUIGameMenu`, `CUIShortCutMenu`, `CUIScreenMsg` and the HP/MP flash on the 800x600 X coordinates instead of the
centered ones. The offset is `(Resolution::GetUiWidth() - 800) / 2`: 0 at 800x600, 400 at 1600x900, 240 at 1280x768
and 560 at 1920x1080. `false` restores the centered positions of Frija. Y is not changed anywhere.

- The status bar block is anchored to `pBarOrigin`. With the switch on, `ResetBarOrigin` sets its X to
  `-pCurrent->width / 2` (the centered formula minus the offset), so the 800x600 block sits at X=0. The docked
  `QuickSlot` layers are relative to `pBarOrigin`, so they move with the bar.
- `CUIFadeYesNo` (`m_nType` dialogs, including the 155x44 task-complete/user/party-quest alarms), `CUIGameMenu` and
  `CUIShortCutMenu` are all `CFadeWnd`/`CWnd` children of `pOrgWindow`. Their X comes from `CFadeWnd::SetOption`, so
  `CFadeWnd::SetOption` (TMS121 `0x0056D212`, TMS113 `0x0052E770`) is hooked. The hook subtracts the offset from `pt0.x`, `pt.x` and `pt1.x`
  only when the IGObj vtable is one of `CUIFadeYesNo` (TMS121 `0x00CAD43C`, TMS113 `0x00B180B8`), `CUIGameMenu` (TMS121 `0x00CB6928`, TMS113 `0x00B20230`) or
  `CUIShortCutMenu` (TMS121 `0x00CB69C4`, TMS113 `0x00B202C8`). This covers all `CUIFadeYesNo` Create* functions with one hook and leaves the login
  `CFadeWnd` subclasses (`CUICharDetail`, `CUILoginDesc`, `CLoginUtilDlg`, `CUIChannelSelect`) untouched.
- On a resolution change, existing windows of those three classes are moved by `oldOffset - newOffset`: the stored
  points `m_pt0`/`m_pt`/`m_pt1` X (`0xA4`/`0xAC`/`0xB4` on TMS121, `0x8C`/`0x94`/`0x9C` on TMS113) and the layer's relative X are changed, because
  `CFadeWnd::Fade` RelMoves the layer to `m_pt` on fade-in. The old `RelocateWindow` special case for
  `gGameMenu`/`gShortCutMenu` no longer adds `(to.width - from.width) / 2` to X while this switch is on; its Y logic
  stays.
- `CUIScreenMsg` layers are created directly on `pOrgWindow` (no CWnd). Its two X immediates, `LayoutScrMsg` and
  `MoveUp` (TMS121 `0x009D3E2A`/`0x009D4136`, TMS113 `0x008B1499`/`0x008B17A5`; both original 504), are written as `504 - offset`. A resolution change
  writes them and calls `CUIScreenMsg::AdjustPosition` (`0x009D3D41`) so the existing messages move too. The quick-slot
  Y offset bytes (`-78`/`-9`) are not touched.
- The HP/MP flash spawners (TMS121 `sub_A21055`/`sub_A212E9`, TMS113 `sub_8EF8F7`/`sub_8EFB93`) load their layer with `CAnimationDisplayer::LoadLayer`
  on `pOrgWindow` at hardcoded `(218, 580)`/`(326, 580)`, with the HP/MP gauge layers
  (TMS121 `+0x13C8`/`+0x13CC`, TMS113 `+0x818`/`+0x81C`) as overlay. Their `CWndMan::GetOrgWindow` calls (TMS121 `0x00A2114F`/`0x00A213E3`, TMS113 `0x008EF9F1`/`0x008EFC8D`) are redirected to
  a getter that returns `pBarOrigin` (the same origin as the gauge layers), so the layer is created directly on it
  with its coordinates unchanged and stays on the gauge at any resolution. Patching only their X immediates instead
  put them at the wrong place (behind the bar).
- The two screen-message patch sites are checked (push opcode `0x68` and original immediate) once in
  `Resolution::Hook`; a mismatch logs and leaves `LeftAlignedUI` off instead of patching an unknown client.
  `CFadeWnd::SetOption` (`55 8B EC`) is checked for its prologue before `SHOOK`, and the two flash redirects are
  checked by `RedirectCall` (opcode `E8` to `GetOrgWindow`). An unknown version selects the TMS113 tables and fails
  these checks, so the feature stays off. `CAnimationDisplayer::RegisterOneTimeAnimation` takes a duration argument
  on TMS121 but only the layer on TMS113 (`retn 4`), so each version has its own hook into the shared flash fix.
- `pUiCenter` (buff icons) and `pScreenOrigin` (weather) are not touched, and neither are NPC or centered dialogs.
