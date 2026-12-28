# Auto-update

`Updater` in `Launcher` compares its version with the latest release on GitHub before the client is started, asks the player and replaces `Launcher.exe` and `Hook.dll`. The Debug build doesn't contain the calls. `AutoUpdate=false` in `Hook.ini` switches it off.

- A release must have a tag like `v1.2.3`, the same numbers in `Version.rc` and the file `Frija-TMSLauncher-v1.2.3.zip` with the three files at its top level. Anything else is refused or not offered. `gh release create` needs `--latest`, which is the default; a prerelease is never offered.
- The version comes from the redirection of `releases/latest`, not from the API of GitHub, which allows only 60 requests per hour and address.
- The check may take 3 seconds (`kCheckTimeout`). Every failure before the question is silent, every failure after it shows the reason, and the client always starts with the old version.
- Windows can rename a file that is in use but not overwrite it. So the old files become `*.old`, which also works while another client is running. `CleanUp` deletes them at a later start and repairs an update that was interrupted while `Hook.dll` was replaced.
- The version of both downloaded files is checked before anything is replaced. The zip is extracted with the `tar.exe` of Windows 10 1803 and later.
- `IniFile::AddMissing` only adds keys with their comments to `Hook.ini` of the player. It never changes or removes a line. It's the launcher that is already installed that does this, so a change there works only from the next update on.
- "Don't remind me of this version" is saved as `SkippedVersion` in `HKCU\Software\Frija-TMSLauncher`.
- `Updater.cpp` is UTF-8 with a BOM because of the Chinese text. The common controls 6 manifest for `TaskDialogIndirect` is in it as well.
