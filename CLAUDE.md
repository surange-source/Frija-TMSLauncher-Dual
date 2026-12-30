# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

A launcher for TW MapleStory (TMS) clients v113-v194, based on zhyonc/TMSLauncher. `Launcher.exe` starts `MapleStory.exe` suspended and injects `Hook.dll`, which patches the client in memory so it can connect to a custom server.

## Build

Visual Studio C++ solution, toolset v143. From PowerShell:

```powershell
$msbuild = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -find 'MSBuild\**\Bin\MSBuild.exe' | Select-Object -First 1
& $msbuild Frija-TMSLauncher.sln /m /p:Configuration=Release /p:Platform=x86   # or Configuration=Debug
```

Output goes to `Release\` or `Debug\` at the solution root: `Launcher.exe`, `Hook.dll` and, in `Release\` only, a copy of `Hook.ini` for the package.

Every build of `Hook` runs `Hook/UpdateIni.ps1`, which brings `Hook.ini` in `GAME_DIR` (read from `Launcher.cpp`) up to date: new keys and comments are added, every value that is already set there is kept. Never copy `Hook/Hook.ini` over it. A new setting only has to be added to `Hook/Hook.ini`.

- **x86 only.** The client is 32-bit, the prebuilt `Hook/lib/*.lib` are x86 only and the loader stub in `Launcher/Injector.cpp` is x86 code, so the solution has no x64 configuration.
- Keep both projects on the same toolset. `Hook.dll` and `Launcher.exe` use the Visual C++ runtime DLLs, and a newer toolset needs a newer runtime on the player's computer.
- `Debug|Win32` for `Hook` deliberately uses `/MD` and `NDEBUG`. The prebuilt libs are locked to `MD_DynamicRelease` and `_ITERATOR_DEBUG_LEVEL=0`, so switching to `/MDd` or `_DEBUG` breaks linking.
- `Version.rc` at the solution root holds the version number in the file properties of `Launcher.exe` and `Hook.dll`. Both projects compile it. Before a release, set it to the new tag and rebuild.
- There are no automated tests or lint. Verifying behaviour means running against a real client.

## Running

- **Release**: put `Launcher.exe`, `Hook.dll` and `Hook.ini` in the MapleStory directory and run `Launcher.exe` (it requires administrator).
- **Debug** (F5 in Visual Studio, with `Launcher` as the startup project): `IS_DEV` follows `_DEBUG` in `Launcher/Launcher.cpp`, so the Debug build starts the client in `GAME_DIR`. `Hook.dll` is loaded from next to `Launcher.exe`, in `Debug\`. `Hook.ini` is only read from the client directory, for every build. `Hook.dll` can't be rebuilt while that client is running.
- `DEBUG(...)` and `SCANRES(...)` go to `OutputDebugString` (view with DebugView) and compile to nothing unless `IS_DEBUG_MODE` is true, which only the `Debug|Win32` build sets.

## Configuration

Two places, both exposed through `namespace Config` in `Hook/Resources/Config.h`:

- `Hook.ini`: server address, login port, `AutoUpdate` (read by `Launcher`, not by `Config.cpp`), window title, `DoubleJump`, `NoMeleeSwing`, `NoActionLock`, `PrimaryStatOnly`, `SameSexMarriage`, `NoSkillJobLimit`, `NoCashGenderLimit`, `AutoSkill`, `SpiritClawNoConsume`, `LeftAlignedUI` and `LongQuickSlot` (`true` or `false`). Read at runtime by the hand-written parser in `Hook/Config.cpp`, which also holds the defaults used when the file or a key is missing. Section names are ignored. The file is UTF-8 and `WindowTitle` is converted to the system ANSI code page, because the client uses ANSI window APIs.
- `Hook/icon.ico`: game window icon, embedded in `Hook.dll`. It is set on the window class when the client registers it (taskbar) and on the window with `Wnd::SetIcon` (title bar). The taskbar keeps the class icon, so setting it after the window is created is too late. `Launcher/icon.ico` is only the icon of `Launcher.exe`.
- `const` values in `Config.h` (connect key, packet XOR, WZ key, damage skin, max damage without an announcement, no attack limit, more HP and MP, multi-client, skip logo, remove login buttons, change resolution, change skill effect, change damage number, memory saver, fast point allocation, Chinese attack range): changing them requires a rebuild.

## Architecture

### Startup sequence

The client executable is packed, so its code cannot be scanned or patched at injection time. The order is:

1. `Injector::Run` creates the process suspended and redirects the main thread through a small `LoadLibraryW` stub. The thread is resumed in the `Injector` destructor, which terminates the process instead if injection failed.
2. `DllMain` loads `Hook.ini`, then runs `Hook::Install`, which hooks only six Windows APIs: `GetStartupInfoA`, `CreateMutexA`, `RegisterClassA`, `RegisterClassExA`, `CreateWindowExA`, `ImmAssociateContext`. It must not run in another thread: the main thread could then call `GetStartupInfoA` before it is hooked, and no patch would be applied.
3. The first `GetStartupInfoA` call coming from `MapleStory.exe` is the "unpacked" signal. `GetStartupInfoA_Hook` in `Hook/Hook.cpp` then scans the module sections and applies every patch in order. **New client patches belong here**, not in `Hook::Install`.
4. The first `ImmAssociateContext` call means game data is loaded, so anything that needs WZ resources at startup belongs there. Nothing does at the moment: `DamageSkin` loads a skin when it is needed.

Each patch returns `bool`. Failure is logged and startup continues, so a feature that does not match the client version fails silently in Release builds.

### Finding client code across versions

Addresses are fixed per version (TMS113 and TMS121 only; other versions stay Unknown and every check fails). Each feature keeps a per-version address table and compares the existing code first, changing nothing if it differs. `Rosemary` remains only for `HookEx::Mount` and the MemorySDK helpers (`SADDR`/`SHOOK`).

- `IWzGr2D__RenderFrame_Hook` recognises the VM-protected caller by the bytes at its return address (the TMS152+ cases in AntiCheat.cpp never match on TMS113/TMS121).
- `ClientVersion` (`Hook/Resources/ClientVersion.h`) detects TMS113 vs TMS121 at unpack time by comparing the entry bytes of one function of each version (see `ClientVersion.cpp`). Most ported features keep a per-version address table and select it with `ClientVersion::Get()`; an unknown version falls back to the TMS113 table and fails every check. TMS121 support status per feature: ported — AntiCheat, Logo, LoginUI, ScreenShake, CashShop, MemorySaver::HookRelease and HookFiles, ErrorLog, AttackLimit, DamageCap, SkillEffect, SysOpt, StatWindow (numbers and wide detail window), ActionLock, PointAllocation, MeleeSwing, AvatarPath, DoubleJump, QuickSlot, LongQuickSlot (both versions), LeftAlignedUI (both versions), Chair, ItemPath, SameSexMarriage, PointAllocation::HookAnyJob, NpcDialog, CashGender, CashShop CS_ITEM_ROWS, NameTag, ChatBalloon, MaxLevel, EquipSkill, ItemMaker, NewSkill (except the per-level description hook, see docs/features/new-skill.md), SkillCast, SpiritClawNoConsume (TMS121 only), BuffTime, AutoSkill, Gr2D (Gr2D_DX8.dll RVAs), Resolution (see below), MaxHp. LongValue and NewAction are TMS113 only for now (their TMS121 layouts differ and have no verified addresses; see docs/features/long-value.md and docs/features/new-action.md) (TMS121 GW_CharacterStat HP/MP slots are still 16-bit TSecType<short> at the same offsets 0x63/0x6B/0x73/0x7B; only the read/write/decode sites moved — 89 reads, 17 writes, 9 decodes, plus the total/add/button sites in MaxHp.cpp; the packet tail format is shared, so a TMS121 server must append the same tail as Frija-v113 for HP>30000), and Launcher LargeAddress (TMS113 `0x4BDA85E1`, TMS121 `0x4C8FD4B5`). UiScale was removed entirely, so 2K/4K window enlargement no longer exists on either version. DamageNumber and DamageSkin are enabled and retested in game on TMS121 (2026-12-23): numbers/misses render, the SysOpt visibility check boxes hide/show them. DamageNumber must keep the per-version signatures (OnHit 13 values on TMS113, 14 on TMS121; ShowDamage 4 vs 5) or the stack shifts and the client hangs on the first hit.

SkillEffect on TMS121: `CMob::LoadLayer` has one more stack value than TMS113, so SkillEffect.cpp keeps a separate trampoline and hook per version (never share the six-value hook); see docs/features/skill-effect.md for the other TMS121 differences (shared CBullet list and vtable, MakeLayer_Fog_OneTile, bullet effect offsets). MeleeSwing on TMS121: `CUserLocal::TryDoingMeleeAttack` has 13 parameters (this + 12 stack values) and the hook/trampoline must declare exactly 12 stack parameters; an extra one over-pops the stack after every skill attack (see docs/features/melee-swing.md). Every `__fastcall` hook that forwards a `__thiscall` function must declare the same number of stack parameters as the client's call sites push.

Resolution on TMS121: the screen value table in Resources/ResolutionTable.h is split into kScreenValues113 (all 262 immediates) and kScreenValues121 (244 immediates; every TMS113 immediate is covered except the two state icon immediates 0x00A2C45D/0x00A2C9D7, which are obsolete because TMS121 computes that position from the screen width at run time — the count gap is TMS121 functions that merged several TMS113 immediates into one). Resolution.cpp selects every address/offset/function by ClientVersion (see Pick<>), evaluated at run time (never in a namespace-scope static initializer, which would run before ClientVersion::Init). TMS121 differences from TMS113: CWnd gained m_pAnimationLayer/m_pOverlabLayer (width/height moved to 0x24/0x28), CWndMan m_hWnd moved to 0xD0 and m_pOrgWindow to 0x100, CConfig has three HKEY fields (0x11C/0x120/0x124), saved window positions at 0x128/0x1C4 with 39 slots, GetUIWndPos/GetUIWndPosText merged into one index-6-only function, the stage is a ZRef<CStage> at 0xDA6EF0 (pointer at 0xDA6EF4), and the CUIStatusBar layers that hang on the window origin are 0x18, 0x14E0, 0x14E8, 0x14EC, 0x14F0, 0x13C8..0x13D4, 0x14D4 (the ones OnCreate calls Putorigin(GetOrgWindow()) on; PDB type shifted by +0x28). CheckScreenValues skips the dialog centers on TMS121 at startup (data not initialized yet); set_stage_Hook logs them on the first stage. The party search layer relocation (`CWvsContext` +0x3588/0x358C on TMS121) and the radio window re-show (`CRadioManager` singleton 0xDA45F0, `ShowUI` 0x7E618F; same field layout as TMS113) in RelocateWindows run on both versions. SysOpt's new rows (resolution combo) still need UI2.wz; without it the original system option window is kept.

### Network

`connect_Hook` in `Hook/Network.cpp` identifies a login connection by the client's hardcoded port 8484 (`defaultPort`), not by the configured `LoginServerPort`. For channel connections, `127.0.0.1` from the server is replaced with the configured address while keeping the port; any other IP is used as is.

`recv_Hook` must stay installed even when the XOR value is 0: it captures the Maple version from the first packet, and `HookEx::Mount` receives a pointer to that value at startup, before it is known.

`send_Hook` must not change the caller's buffer, because the client sends the unsent part again after a partial send or `WSAEWOULDBLOCK`.

### Prebuilt libraries

`MemorySDK` (scanning, patching, `SHOOK`/`SADDR` hooking, logging) and `HookEx` (WZ/IMG mounting, resource manager access) ship as headers and `.lib` only; their source is not in this repository. `Hook/com/` declares the client's own COM interfaces (`IWzProperty`, etc.), where method order must match the client's vtable.

### Character sets

`Hook` builds as MultiByte and `Launcher` as Unicode, so unsuffixed Win32 names resolve to the `A` variants in `Hook` and the `W` variants in `Launcher`.

## Features

Every feature has its own file in `docs/features/` with how it works, why it is done this way and what must not change. **Read the file before changing a feature**, and also the files of the features it touches. This table is only the index, so don't repeat the details here.

| Feature | Source | Shared with Frija-v113 |
|---|---|---|
| [Auto-update](docs/features/auto-update.md) | `Updater`, `IniFile` (Launcher) |  |
| [4GB of memory](docs/features/large-address.md) | `LargeAddress` (Launcher), `HighAddress` |  |
| [Memory saver](docs/features/memory-saver.md) | `MemorySaver`, `ResMan` |  |
| [Error log](docs/features/error-log.md) | `ErrorLog` |  |
| [Resolution](docs/features/resolution.md) | `Resolution`, `Gr2D`, `SysOpt`, `Resources/ResolutionTable.h` | yes |
| [Left-aligned UI](docs/features/left-aligned-ui.md) | `Resolution` (`LeftAlignedUI`) |  |
| [Quick slots](docs/features/quick-slots.md) | `QuickSlot` |  |
| [Detail window](docs/features/detail-window.md) | `StatWindow` |  |
| [Skill effect opacity](docs/features/skill-effect.md) | `SkillEffect`, `Gr2D`, `SysOpt` |  |
| [Damage numbers](docs/features/damage-numbers.md) | `DamageNumber`, `SysOpt` | yes |
| [Damage cap](docs/features/damage-cap.md) | `DamageCap` | yes |
| [Damage skin](docs/features/damage-skin.md) | `DamageSkin` | yes |
| [Attack limit](docs/features/attack-limit.md) | `AttackLimit` | yes |
| [Max HP and MP](docs/features/max-hp.md) | `MaxHp` | yes |
| [Double jump](docs/features/double-jump.md) | `DoubleJump` |  |
| [Melee swing](docs/features/melee-swing.md) | `MeleeSwing` | yes |
| [Action lock](docs/features/action-lock.md) | `ActionLock` |  |
| [Point allocation](docs/features/point-allocation.md) | `PointAllocation` | yes |
| [Hairs and faces](docs/features/hairs-and-faces.md) | `AvatarPath`, `ResMan` | yes |
| [Cash shop](docs/features/cash-shop.md) | `CashShop` | yes |
| [Screen shake](docs/features/screen-shake.md) | `ScreenShake` |  |
| [Chairs](docs/features/chair.md) | `Chair`, `ItemPath` |  |
| [Item images](docs/features/item-path.md) | `ItemPath` | yes |
| [NPC dialog](docs/features/npc-dialog.md) | `NpcDialog` |  |
| [Cash gender](docs/features/cash-gender.md) | `CashGender` |  |
| [Same-sex marriage](docs/features/same-sex-marriage.md) | `SameSexMarriage` |  |
| [Name tags](docs/features/name-tag.md) | `NameTag` |  |
| [Chat balloons](docs/features/chat-balloon.md) | `ChatBalloon` |  |
| [Max level](docs/features/max-level.md) | `MaxLevel` | yes |
| [LONG values](docs/features/long-value.md) | `LongValue` |  |
| [Equipment skills](docs/features/equip-skill.md) | `EquipSkill` | yes |
| [Item maker](docs/features/item-maker.md) | `ItemMaker` | yes |
| [Newer skills](docs/features/new-skill.md) | `NewSkill`, `SkillFormula` |  |
| [New actions](docs/features/new-action.md) | `NewAction` |  |
| [Skill casting](docs/features/skill-cast.md) | `SkillCast` |  |
| [Spirit Claw without stars](docs/features/spirit-claw.md) | `SpiritClawNoConsume` |  |
| [Buff time](docs/features/buff-time.md) | `BuffTime` |  |
| [Automatic skills](docs/features/auto-skill.md) | `AutoSkill`, `Preference` | yes |

These rules come from single features but apply to every change:

- Addresses can be above `0x80000000`. Never treat a pointer as a signed number or use its top bit ([4GB of memory](docs/features/large-address.md)).
- A damage value of the client can be a code. Never calculate with it without decoding it ([Damage cap](docs/features/damage-cap.md)).
- Never patch a value of `ResolutionTable.h` elsewhere, it is written again at every change of the size ([Resolution](docs/features/resolution.md)).
- HP, MP and their maximum are stored in a format of our own. Never read or write them directly ([Max HP and MP](docs/features/max-hp.md)).
- What is shared with the server has to be changed on both sides.

### Records of a change

- A new feature gets a file in `docs/features/` and a row in the table. A changed feature gets its file updated in the same commit. Write down what the code can't tell: the reason, client behaviour that was found out, and what was tried and rejected.
- The history belongs in git, not in these files. A commit message is in Traditional Chinese: a title, an empty line, then the reason, what changes for the player and which other features or the server are affected. A tiny change needs only the title.

## WZ/IMG modes

The client's data layout selects the mode at runtime; see `README.md` for preparing each one.

- IMG mode (v113-v194): no `Base.wz` in the client root, with a `Data` folder formatted by `MoveImg.bat`.
- Multiple WZ mode (v113-v158): `Base.wz` plus numbered files such as `Character2.wz`.
- The damage skins need `Effect2.wz` in the client root. Without it the client keeps its own numbers.
- The hairs and faces of newer clients belong in `Face` and `Hair` of `Character2.wz`.
