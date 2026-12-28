# Hairs and faces

`AvatarPath` draws the hairs and faces of newer clients, whose ids don't start with 2 or 3. TMS113 and TMS121.

- The client tells the kind by `id / 10000`: 2, 5 and 8 are faces, 3, 4, 6 and 7 hairs. `ItemConstants.isFace` in Frija-v113 must use the same numbers.
- Only three places limit the kind: the path of the picture, the window of the stylists and `CItemInfo::GetItemInfo`.
- A picture that is missing closes the client. So `Resolve` asks once per id whether it exists and otherwise uses the first color of the style, then 20000 or 30000. The color of a face is its hundreds digit, the one of a hair its last digit.
- A file without `default` at its top level counts as missing. Some converted faces have it inside of `info`.
- `ResMan::Exists` calls the method behind `IWzResMan::GetObjectA`, because the client's function throws. The vtable slot is the one of TMS113.
- `Character2.wz` is read from the disk instead of being mapped into memory ([Memory saver](memory-saver.md)).
