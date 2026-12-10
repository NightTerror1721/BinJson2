# BinJson 2

Compact, validated, self-describing binary format for the JSON data model, plus binary
data, typed arrays, GUIDs, timestamps and application-registered types.

* **Independent.** One assembly (`BinJson2.asmdef`) with no references at all and
  `noEngineReferences: true`. It does not know Unity or any game type. Engine types
  such as vectors are registered by the application like any other user type
  (fixed-size structs with a declared layout, or extensions with a converter).
* **Compact.** Per-document key table, varints, small values inside the type byte,
  typed arrays and blocks of structs.
* **Safe.** 32-byte container header with xxHash64, optional HMAC-SHA256 and Deflate,
  read limits checked before any allocation, one exception type with error code,
  offset and path.

| Item | Content |
|------|---------|
| `Runtime/` | The library (namespace `BinJson2`) |
| `BinJson2.asmdef` | Unity assembly definition: no references, no engine references |
| `BinJson2.csproj` | .NET Standard 2.1 build of the same sources, used outside Unity |
| `../../spec/FORMAT.md` | Normative format specification |
| `../../spec/vectors/` | Test vectors every implementation must pass |
| `../../spec/baseline.md` | Measurements of the legacy BinJson used as the starting point |
| `../BinJson2.Tests/` | NUnit tests (`BinJson2.Tests.asmdef`, Editor only) |

## Status

Phases F0 to F6. **F1 (core)**: `BJWriter`, `BJReader`, `BJKeyMap`, read limits, errors and
`BJSelfTest`, for null, bool, integers, floats, strings (with optional interning), binary,
arrays, objects, guids and timestamps.
**F2**: DOM (`BJValue`, `BJObject`, `BJArray`, deep equality, `Freeze`, `DeepClone`),
JSON text (`BJJson`) and the legacy format (`BJLegacyV1`).
**F3**: containers (`BJContainer`, `BJDocument`, `BJSectionsWriter`: header, xxHash64,
HMAC-SHA256 with `BJIntegrityKey`, Deflate, sections) and files (`BJFile`: atomic writes with
two rotating backups, reads with fallback, `ReadAny` for BinJson 2 and legacy files).
**F4**: typed arrays, registered types (`BJTypeRegistry`: structs with a `BJStructLayout`,
blocks of structs, extensions with a `BJConverter<T>`), `IBJWritable`, their DOM classes
(`BJTypedArray`, `BJStruct`, `BJBlock`, `BJExtension`) and JSON forms, `BJDump`
(annotated hex dump and `BJStats`) and the complete `BJSelfTest` (it can also check the
game's registry: `BJSelfTest.Run(gameTypes)`).
**F5** (game side, outside this library, in `Assets/Rollingcube/Source/IO/BinJson2/`): `RQBinTypes`
(the game's registry: Unity vectors, quaternion and colours, plus the old BinJson integer width
markers), `RQFormats` (container kinds, content versions, type ids) and `BinJsonBridge` (old
`BJsonValue` ⇄ `BJValue`, exact type for type). The level editor clipboard uses BinJson 2.
**F6** (game side, `Assets/Rollingcube/Source/Editor/BinJson2/`): the *Rollingcube › BinJson 2 Inspector*
window (also *Assets › Open in BinJson 2 Inspector*). It opens .bjson, .rqsav, .rqlevel and level .bytes of
both versions and BinJson 2 JSON, and shows a tree, JSON, an annotated dump and a report (header, xxHash64/HMAC,
sections, statistics, old reader check). Its Batch tab checks or converts whole folders (JSON, BinJson 2, v1).

## Registered types and typed arrays (F4)

```csharp
// In the game, once at start-up (the library knows no engine type):
[StructLayout(LayoutKind.Sequential, Pack = 1)]   // no padding: the record is the struct's memory
struct LevelRecord { public byte Flags; public int Score; public uint TimeMs; }

var types = new BJTypeRegistry();
types.RegisterStruct<Vector3>(1, "vec3", BJStructLayout.Create(("x", BJFieldType.Float32),
    ("y", BJFieldType.Float32), ("z", BJFieldType.Float32)));      // size checked against sizeof(T)
var records = types.RegisterStruct<LevelRecord>(20, "level_record", BJStructLayout.Create(
    ("flags", BJFieldType.UInt8), ("score", BJFieldType.Int32), ("time_ms", BJFieldType.UInt32)));
types.RegisterExtension<LuaTable>(40, "lua_table", new LuaTableConverter());
types.Seal();                                      // immutable, shareable between threads

using var w = new BJWriter(new BJWriterOptions(types: types));
w.BeginObject();
w.WriteStruct("spawn", new Vector3(1, 2, 3));      // 10 01 0c + 12 bytes
w.WriteBlock("records", records, recordArray);     // one copy, no lookup per record
w.WriteArray("ids", idSpan);                       // typed int array: zigzag varints
w.WriteExtension("script", luaTable);              // payload is an independent root
w.EndObject();

var r = new BJReader(bytes, BJReadLimits.Pack, types);   // known sizes are checked
Vector3 spawn = r.ReadStruct<Vector3>();           // also from [x,y,z] or {"x":…} (hand-written JSON)
LevelRecord[] all = r.ReadBlock(records);
int[] ids = r.ReadInt32Array();                    // typed or normal array
```

Without the registry, structs, blocks and extensions are read as opaque values and written
back unchanged. JSON shows known types by name (`{"$vec3":{"x":1.0,…}}`, `{"$level_record[]":[…]}`)
when `BJJsonOptions.Types` is given, and the raw forms (`$struct`, `$block`, `$ext`) otherwise.
`ReadInt32ArrayInto` and `ReadBlockInto` fill a span over an array (C# 9 does not let a
`stackalloc` span reach a method of the `BJReader` ref struct).

## DOM and JSON (F2)

```csharp
var level = new BJObject { ["name"] = "Nivel 1", ["size"] = new BJArray { 10, 4, 10 } };
byte[] bare = ((BJValue)level).Encode();           // bare value (files always get a container)
BJValue back = BJValue.Decode(bare, BJReadLimits.Pack);
string json = BJJson.Serialize(back, new BJJsonOptions(indent: 2));
BJValue again = BJJson.Parse(json);                  // equal to back, types included
BJValue old = BJLegacyV1.Import(legacyBytes, BJReadLimits.Trusted, out int duplicateKeys);
```

## Files (F3)

```csharp
static readonly BJFourCC SaveKind = new BJFourCC("RQSV");   // kinds are chosen by the game

byte[] file = BJContainer.Encode(writer, new BJEncodeOptions(SaveKind, contentVersion: 3,
    BJCompression.Auto, key: integrityKey));            // Auto: Deflate over 4 KiB when it saves 10 %
BJFile.WriteAtomic(path, file);                          // x.tmp, flush, verify, x -> x.bak1 -> x.bak2

using var result = BJFile.ReadWithFallback(path, BJReadLimits.Save, integrityKey, SaveKind);
if (result.Found)                                        // x, then x.bak1, x.bak2, x.tmp
{
    BJValue save = result.Document!.ReadRoot();          // or CreateReader(); both stop working after Dispose
    if (result.UsedFallback) { /* tell the player; result.Attempts says why each copy failed */ }
}
else if (!result.NoneExists) { /* every copy is damaged */ }

using var sections = new BJSectionsWriter();             // independent roots, readable one by one
sections.Add("profile", 1, profileWriter);
sections.AddRaw("unknown", 4, oldDocument.GetRawSection("unknown"));   // kept verbatim
```

A key makes the MAC mandatory: a file without one is rejected (`HmacKeyRequired`), so it
cannot be stripped. `BJFile` does not serialize writers: one file, one writer at a time.


## Writing and reading (F1)

```csharp
using var w = new BJWriter();               // buffer from ArrayPool, returned by Dispose
w.BeginObject();                            // count unknown: patched and compacted by EndObject
w.Write("lives", 3);
w.BeginArray("spawn", 3);                   // count known: final header right away
w.Write(1.5f); w.Write(0f); w.Write(-2f);
w.EndArray();
w.EndObject();
byte[] bytes = w.ToArray();                 // or w.WrittenSpan, w.CopyTo(stream); w.Reset() to reuse

static readonly BJKeyMap Fields = new BJKeyMap("lives", "spawn");

var r = new BJReader(bytes, BJReadLimits.Save);
try
{
    r.BeginObject(out int count);
    for (int i = 0; i < count; i++)
    {
        switch (r.ReadKey(Fields))           // field number, or -1
        {
            case 0: lives = r.ReadInt32(); break;
            case 1: ReadSpawn(ref r); break;  // pass the reader by ref, never by value
            default: r.Skip(); break;
        }
    }
    r.EndObject();
    r.Finish();                              // TrailingBytes if anything follows
}
finally
{
    r.Dispose();                             // returns the reader state to a per-thread cache
}
```

Bad data throws `BJFormatException` (`Code`, `Limit`, `Offset`, `Path`); wrong call order
throws `InvalidOperationException`. `BJSelfTest.Run()` checks this build against the
embedded vectors (the game runs it in development builds, IL2CPP included).
