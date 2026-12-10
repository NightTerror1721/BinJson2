#nullable enable

using System;
using System.Globalization;
using System.Text;

namespace BinJson2
{
    /// <summary>
    /// JSON text to DOM (spec/FORMAT.md, section 13), with the same read limits as the binary reader and errors that
    /// carry line and column. Comments and trailing commas are optional extensions for hand-written files.
    /// </summary>
    internal ref struct BJJsonParser
    {
        private readonly ReadOnlySpan<char> _text;
        private readonly BJReadLimits _limits;
        private readonly BJJsonOptions _options;
        private int _pos;
        private int _depth;
        private long _nodes;
        private StringBuilder? _sb;
        // Inside $arr and struct payloads: every number with '.' or exponent is a double (the type says the precision).
        private bool _preciseFloats;

        public BJJsonParser(ReadOnlySpan<char> text, in BJReadLimits limits, BJJsonOptions options)
        {
            _text = text;
            _limits = limits.OrDefault();
            _options = options;
            _pos = 0;
            _depth = 0;
            _nodes = 0;
            _sb = null;
            _preciseFloats = false;
        }

        public BJValue ParseDocument()
        {
            if (_text.Length > _limits.MaxDecodedBytes)
                throw Error(BJErrorCode.LimitExceeded, "JSON text of " + _text.Length + " characters over the limit.", BJLimitKind.DecodedBytes);
            if (_text.Length > 0 && _text[0] == '\uFEFF')
                _pos = 1;
            var value = ParseValue();
            SkipWhite();
            if (_pos != _text.Length)
                throw Syntax("Unexpected text after the root value.");
            return value;
        }

        private BJValue ParseValue()
        {
            SkipWhite();
            if (_pos >= _text.Length)
                throw Syntax("Expected a value, found the end of the text.");
            if (++_nodes > _limits.MaxNodes)
                throw Error(BJErrorCode.LimitExceeded, "More than " + _limits.MaxNodes + " values.", BJLimitKind.Nodes);
            char c = _text[_pos];
            switch (c)
            {
                case '{': return ParseObject();
                case '[': return ParseArray();
                case '"': return BJValue.FromString(ParseString());
                case 't': ExpectWord("true"); return BJValue.True;
                case 'f': ExpectWord("false"); return BJValue.False;
                case 'n': ExpectWord("null"); return default;
                default:
                    if (c == '-' || (c >= '0' && c <= '9'))
                        return ParseNumber();
                    throw Syntax("Unexpected character '" + c + "'.");
            }
        }

        private BJValue ParseArray()
        {
            Enter();
            _pos++;
            var array = new BJArray();
            SkipWhite();
            if (TryConsume(']'))
            {
                _depth--;
                return BJValue.FromArray(array);
            }
            while (true)
            {
                if (array.Count >= _limits.MaxContainerCount)
                    throw Error(BJErrorCode.LimitExceeded, "More than " + _limits.MaxContainerCount + " elements.", BJLimitKind.ContainerCount);
                array.Add(ParseValue());
                SkipWhite();
                if (TryConsume(']'))
                    break;
                Expect(',');
                SkipWhite();
                if (_options.AllowTrailingCommas && TryConsume(']'))
                    break;
            }
            _depth--;
            return BJValue.FromArray(array);
        }

        private BJValue ParseObject()
        {
            Enter();
            _pos++;
            var obj = new BJObject();
            SkipWhite();
            if (TryConsume('}'))
            {
                _depth--;
                return BJValue.FromObject(obj);
            }
            while (true)
            {
                SkipWhite();
                int keyAt = _pos;
                if (_pos >= _text.Length || _text[_pos] != '"')
                    throw Syntax("Expected a key.");
                string key = ParseString();
                if (key.Length > 0 && key[0] == '$')
                {
                    if (key.Length > 1 && key[1] == '$')
                    {
                        key = key.Substring(1);
                    }
                    else
                    {
                        if (obj.Count != 0)
                            throw SyntaxAt(keyAt, "Key \"" + key + "\" starts with '$': write it as \"$" + key + "\" (tagged forms have a single key).");
                        SkipWhite();
                        Expect(':');
                        var tagged = ParseTagged(key, keyAt);
                        SkipWhite();
                        if (!TryConsume('}'))
                            throw Syntax("A tagged form {\"" + key + "\":…} must have a single key.");
                        _depth--;
                        return tagged;
                    }
                }
                SkipWhite();
                Expect(':');
                if (obj.Count >= _limits.MaxContainerCount)
                    throw Error(BJErrorCode.LimitExceeded, "More than " + _limits.MaxContainerCount + " fields.", BJLimitKind.ContainerCount);
                var value = ParseValue();
                if (!obj.TryAdd(key, value))
                    throw new BJFormatException(BJErrorCode.DuplicateKey, "Key \"" + key + "\" appears twice in the object.", keyAt) { Line = LineOf(keyAt), Column = ColumnOf(keyAt) };
                SkipWhite();
                if (TryConsume('}'))
                    break;
                Expect(',');
                SkipWhite();
                if (_options.AllowTrailingCommas && TryConsume('}'))
                    break;
            }
            _depth--;
            return BJValue.FromObject(obj);
        }

        private BJValue ParseTagged(string tag, int at)
        {
            SkipWhite();
            switch (tag)
            {
                case "$bin":
                {
                    string text = ParseStringValue(tag);
                    byte[] bytes;
                    try
                    {
                        bytes = Convert.FromBase64String(text);
                    }
                    catch (FormatException)
                    {
                        throw SyntaxAt(at, "$bin is not valid base64.");
                    }
                    if (bytes.Length > _limits.MaxBinaryBytes)
                        throw Error(BJErrorCode.LimitExceeded, "Binary of " + bytes.Length + " bytes over the limit.", BJLimitKind.BinaryBytes);
                    return BJValue.FromBinaryNoCopy(bytes);
                }
                case "$guid":
                {
                    string text = ParseStringValue(tag);
                    if (!Guid.TryParse(text, out var guid))
                        throw SyntaxAt(at, "$guid is not a guid.");
                    return BJValue.FromGuid(guid);
                }
                case "$time":
                {
                    if (_pos < _text.Length && _text[_pos] != '"')
                    {
                        var number = ParseNumber();
                        if (!number.TryGetInt64(out long ms))
                            throw SyntaxAt(at, "$time must be an ISO 8601 UTC string or whole milliseconds.");
                        return BJValue.FromTimestamp(ms);
                    }
                    string text = ParseStringValue(tag);
                    if (!DateTime.TryParse(text, CultureInfo.InvariantCulture, DateTimeStyles.AdjustToUniversal | DateTimeStyles.AssumeUniversal, out var time))
                        throw SyntaxAt(at, "$time is not an ISO 8601 date.");
                    return BJValue.FromDateTime(DateTime.SpecifyKind(time, DateTimeKind.Utc));
                }
                case "$f64":
                {
                    if (_pos >= _text.Length || !(_text[_pos] == '-' || (_text[_pos] >= '0' && _text[_pos] <= '9')))
                        throw SyntaxAt(at, "$f64 must be a number.");
                    var number = ParseNumber(forceDouble: true);
                    number.TryGetDouble(out double d);
                    return BJValue.FromDouble(d);
                }
                case "$arr":
                    return ParseTypedArray(at);
                case "$struct":
                    return ParseRawStruct(at);
                case "$block":
                    return ParseRawBlock(at);
                case "$ext":
                    return ParseRawExtension(at);
                default:
                    return ParseNamedType(tag, at);
            }
        }

        // ------------------------------------------------------------------ typed arrays and registered types

        private BJValue ParsePrecise()
        {
            bool saved = _preciseFloats;
            _preciseFloats = true;
            try
            {
                return ParseValue();
            }
            finally
            {
                _preciseFloats = saved;
            }
        }

        /// <summary>{"t":"int","v":[…]}</summary>
        private BJValue ParseTypedArray(int at)
        {
            var spec = ParsePrecise();
            if (!spec.TryGetObject(out var obj) || obj.Count != 2 || !obj.TryGetString("t", out var t) || !obj.TryGetArray("v", out var items))
                throw SyntaxAt(at, "$arr must be {\"t\":<element type>,\"v\":[…]}.");
            if (!BJElementTypes.TryParse(t, out var elementType))
                throw SyntaxAt(at, "$arr has an unknown element type \"" + t + "\".");
            int n = items.Count;
            Array data;
            switch (elementType)
            {
                case BJElementType.Bool:
                {
                    var a = new bool[n];
                    for (int i = 0; i < n; i++)
                    {
                        if (!items[i].TryGetBool(out a[i]))
                            throw SyntaxAt(at, "$arr of bool: element " + i + " is not a bool.");
                    }
                    data = a;
                    break;
                }
                case BJElementType.Int:
                {
                    var a = new long[n];
                    for (int i = 0; i < n; i++)
                    {
                        if (!items[i].IsInteger)
                            throw SyntaxAt(at, "$arr of int: element " + i + " is not an integer.");
                        if (!items[i].TryGetInt64(out a[i]))
                            throw new BJFormatException(BJErrorCode.NumberOutOfRange, "$arr of int: element " + i + " does not fit in 64 signed bits.", at) { Line = LineOf(at), Column = ColumnOf(at) };
                    }
                    data = a;
                    break;
                }
                case BJElementType.Float32:
                {
                    var a = new float[n];
                    for (int i = 0; i < n; i++)
                    {
                        if (!items[i].IsNumber || !items[i].TryGetDouble(out double d))
                            throw SyntaxAt(at, "$arr of float32: element " + i + " is not a number.");
                        a[i] = (float)d;
                    }
                    data = a;
                    break;
                }
                case BJElementType.Float64:
                {
                    var a = new double[n];
                    for (int i = 0; i < n; i++)
                    {
                        if (!items[i].IsNumber || !items[i].TryGetDouble(out a[i]))
                            throw SyntaxAt(at, "$arr of float64: element " + i + " is not a number.");
                    }
                    data = a;
                    break;
                }
                case BJElementType.String:
                {
                    var a = new string[n];
                    for (int i = 0; i < n; i++)
                    {
                        if (!items[i].TryGetString(out a[i]))
                            throw SyntaxAt(at, "$arr of string: element " + i + " is not a string.");
                    }
                    data = a;
                    break;
                }
                default:
                {
                    var a = new Guid[n];
                    for (int i = 0; i < n; i++)
                    {
                        var item = items[i];
                        if (item.IsGuid)
                            a[i] = item.AsGuid();
                        else if (!item.TryGetString(out var text) || !Guid.TryParse(text, out a[i]))
                            throw SyntaxAt(at, "$arr of guid: element " + i + " is not a guid.");
                    }
                    data = a;
                    break;
                }
            }
            return BJValue.FromTypedArray(BJTypedArray.Wrap(elementType, data));
        }

        /// <summary>{"id":…,"data":"base64"}</summary>
        private BJValue ParseRawStruct(int at)
        {
            ParseRawFields("$struct", at, false, out int id, out _, out _, out var data);
            BJStructType? type = null;
            if (_options.Types != null && _options.Types.TryGetStruct(id, out var known))
            {
                if (known.Size != data.Length)
                    throw new BJFormatException(BJErrorCode.StructSizeMismatch, "$struct " + known + " with " + data.Length + " bytes, the layout has " + known.Size + ".", at) { Line = LineOf(at), Column = ColumnOf(at) };
                type = known;
            }
            return BJValue.FromStruct(BJStruct.Wrap(id, data, type));
        }

        /// <summary>{"id":…,"size":…,("count":…,)"data":"base64"}</summary>
        private BJValue ParseRawBlock(int at)
        {
            ParseRawFields("$block", at, true, out int id, out int size, out int count, out var data);
            if (size == 0 ? data.Length != 0 : (count >= 0 ? (long)count * size != data.Length : data.Length % size != 0))
                throw SyntaxAt(at, "$block data is not a whole number of records of " + size + " bytes.");
            if (size > 0)
                count = data.Length / size;
            else if (count < 0)
                throw SyntaxAt(at, "$block with records of 0 bytes needs \"count\".");
            if (count > _limits.MaxContainerCount)
                throw Error(BJErrorCode.LimitExceeded, "Block of " + count + " records.", BJLimitKind.ContainerCount);
            BJStructType? type = null;
            if (_options.Types != null && _options.Types.TryGetStruct(id, out var known))
            {
                if (known.Size != size)
                    throw new BJFormatException(BJErrorCode.StructSizeMismatch, "$block of " + known + " with records of " + size + " bytes, the layout has " + known.Size + ".", at) { Line = LineOf(at), Column = ColumnOf(at) };
                type = known;
            }
            return BJValue.FromBlock(BJBlock.Wrap(id, size, count, data, type));
        }

        /// <summary>{"id":…,"data":"base64"}</summary>
        private BJValue ParseRawExtension(int at)
        {
            ParseRawFields("$ext", at, false, out int id, out _, out _, out var data);
            BJExtensionType? type = null;
            _options.Types?.TryGetExtension(id, out type);
            return BJValue.FromExtension(BJExtension.Wrap(id, data, type));
        }

        private BJObject ParseRawFields(string tag, int at, bool block, out int id, out int size, out int count, out byte[] data)
        {
            var spec = ParseValue();
            size = -1;
            count = -1;
            if (!spec.TryGetObject(out var obj))
                throw SyntaxAt(at, tag + " must be an object.");
            int expected = 2;
            if (!obj.TryGetInt32("id", out id) || id <= 0)
                throw SyntaxAt(at, tag + " needs an \"id\" from 1 to 2^31-1.");
            if (block)
            {
                expected++;
                if (!obj.TryGetInt32("size", out size) || size < 0)
                    throw SyntaxAt(at, tag + " needs a \"size\" of 0 or more.");
                if (obj.ContainsKey("count"))
                {
                    expected++;
                    if (!obj.TryGetInt32("count", out count) || count < 0)
                        throw SyntaxAt(at, tag + " has a bad \"count\".");
                }
            }
            if (!obj.TryGetString("data", out var text))
                throw SyntaxAt(at, tag + " needs \"data\" in base64.");
            if (obj.Count != expected)
                throw SyntaxAt(at, tag + " has unknown fields.");
            data = Base64(text, tag, at);
            return obj;
        }

        private byte[] Base64(string text, string tag, int at)
        {
            byte[] bytes;
            try
            {
                bytes = Convert.FromBase64String(text);
            }
            catch (FormatException)
            {
                throw SyntaxAt(at, tag + " data is not valid base64.");
            }
            if (bytes.Length > _limits.MaxBinaryBytes)
                throw Error(BJErrorCode.LimitExceeded, tag + " of " + bytes.Length + " bytes over the limit.", BJLimitKind.BinaryBytes);
            return bytes;
        }

        /// <summary>{"$name":{fields}}, {"$name[]":[{fields}…]} or {"$name":payload} of a type of <see cref="BJJsonOptions.Types"/>.</summary>
        private BJValue ParseNamedType(string tag, int at)
        {
            var types = _options.Types;
            bool block = tag.EndsWith("[]", StringComparison.Ordinal);
            string name = tag.Substring(1, tag.Length - (block ? 3 : 1));
            if (types is null || !types.TryGetByName(name, out var registered) || (block && registered.Kind != BJTypeKind.Struct))
                throw SyntaxAt(at, "Unknown tagged form \"" + tag + "\" (a real key starting with '$' is written \"$" + tag + "\"; registered types need BJJsonOptions.Types).");

            if (registered is BJStructType structType)
            {
                var layout = structType.Layout;
                var value = ParsePrecise();
                try
                {
                    if (!block)
                    {
                        var record = new byte[layout.Size];
                        layout.FromValue(value, record);
                        return BJValue.FromStruct(BJStruct.Wrap(structType.Id, record, structType));
                    }
                    if (!value.TryGetArray(out var records))
                        throw SyntaxAt(at, tag + " must be an array of records.");
                    var data = new byte[(long)records.Count * layout.Size <= _limits.MaxBinaryBytes
                        ? records.Count * layout.Size
                        : throw Error(BJErrorCode.LimitExceeded, "Block of " + records.Count + " records over the binary limit.", BJLimitKind.BinaryBytes)];
                    for (int i = 0; i < records.Count; i++)
                        layout.FromValue(records[i], data.AsSpan(i * layout.Size, layout.Size));
                    return BJValue.FromBlock(BJBlock.Wrap(structType.Id, layout.Size, records.Count, data, structType));
                }
                catch (BJFormatException e) when (e.Line == 0)
                {
                    throw new BJFormatException(e.Code, tag + ": " + e.Detail, at) { Line = LineOf(at), Column = ColumnOf(at) };
                }
            }

            var extension = (BJExtensionType)registered;
            var payload = ParseValue();
            byte[] bytes;
            if (extension.PayloadIsValue)
            {
                using var w = new BJWriter(BJWriterOptions.ForPayload(extension.Registry, null));
                w.WriteValue(payload);
                bytes = w.ToArray();
            }
            else
            {
                if (!payload.IsBinary)
                    throw SyntaxAt(at, tag + " holds raw bytes: {\"$bin\":\"…\"}.");
                bytes = payload.AsBinary().ToArray();
            }
            if (bytes.Length > _limits.MaxBinaryBytes)
                throw Error(BJErrorCode.LimitExceeded, tag + " of " + bytes.Length + " bytes over the limit.", BJLimitKind.BinaryBytes);
            return BJValue.FromExtension(BJExtension.Wrap(extension.Id, bytes, extension));
        }

        private string ParseStringValue(string tag)
        {
            if (_pos >= _text.Length || _text[_pos] != '"')
                throw Syntax(tag + " must be a string.");
            return ParseString();
        }

        private BJValue ParseNumber(bool forceDouble = false)
        {
            int start = _pos;
            bool isFloat = false;
            if (_text[_pos] == '-')
                _pos++;
            if (_pos >= _text.Length || !IsDigit(_text[_pos]))
                throw Syntax("Invalid number.");
            if (_text[_pos] == '0')
            {
                _pos++;
                if (_pos < _text.Length && IsDigit(_text[_pos]))
                    throw SyntaxAt(start, "Numbers cannot have leading zeros.");
            }
            else
            {
                while (_pos < _text.Length && IsDigit(_text[_pos]))
                    _pos++;
            }
            if (_pos < _text.Length && _text[_pos] == '.')
            {
                isFloat = true;
                _pos++;
                if (_pos >= _text.Length || !IsDigit(_text[_pos]))
                    throw Syntax("Expected a digit after the decimal point.");
                while (_pos < _text.Length && IsDigit(_text[_pos]))
                    _pos++;
            }
            if (_pos < _text.Length && (_text[_pos] == 'e' || _text[_pos] == 'E'))
            {
                isFloat = true;
                _pos++;
                if (_pos < _text.Length && (_text[_pos] == '+' || _text[_pos] == '-'))
                    _pos++;
                if (_pos >= _text.Length || !IsDigit(_text[_pos]))
                    throw Syntax("Expected a digit in the exponent.");
                while (_pos < _text.Length && IsDigit(_text[_pos]))
                    _pos++;
            }

            var span = _text.Slice(start, _pos - start);
            if (!isFloat && !forceDouble)
            {
                if (long.TryParse(span, NumberStyles.AllowLeadingSign, CultureInfo.InvariantCulture, out long l))
                    return BJValue.FromInt64(l);
                if (span[0] != '-' && ulong.TryParse(span, NumberStyles.None, CultureInfo.InvariantCulture, out ulong u))
                    return BJValue.FromUInt64(u);
                // Too big for any integer: a 64-bit float.
            }
            if (!BJJsonNumbers.TryParseDouble(span, out double d) || double.IsInfinity(d))
                throw SyntaxAt(start, "Number out of the range of a 64-bit float.");
            if (isFloat && !forceDouble && !_preciseFloats && BJJsonNumbers.ReadsAsSingle(d))
                return BJValue.FromSingle((float)d);
            return BJValue.FromDouble(d);
        }

        private string ParseString()
        {
            int start = _pos;
            _pos++;
            int run = _pos;
            // Fast path: no escapes.
            while (_pos < _text.Length)
            {
                char c = _text[_pos];
                if (c == '"')
                {
                    var text = _text.Slice(run, _pos - run).ToString();
                    _pos++;
                    CheckString(text, start);
                    return text;
                }
                if (c == '\\')
                    break;
                if (c < 0x20)
                    throw Syntax("Control character in a string (use \\u" + ((int)c).ToString("x4", CultureInfo.InvariantCulture) + ").");
                _pos++;
            }

            var sb = _sb ??= new StringBuilder();
            sb.Clear();
            sb.Append(_text.Slice(run, _pos - run));
            while (true)
            {
                if (_pos >= _text.Length)
                    throw SyntaxAt(start, "Unterminated string.");
                char c = _text[_pos];
                if (c == '"')
                {
                    _pos++;
                    break;
                }
                if (c < 0x20)
                    throw Syntax("Control character in a string.");
                if (c != '\\')
                {
                    sb.Append(c);
                    _pos++;
                    continue;
                }
                _pos++;
                if (_pos >= _text.Length)
                    throw SyntaxAt(start, "Unterminated string.");
                char e = _text[_pos++];
                switch (e)
                {
                    case '"': sb.Append('"'); break;
                    case '\\': sb.Append('\\'); break;
                    case '/': sb.Append('/'); break;
                    case 'b': sb.Append('\b'); break;
                    case 'f': sb.Append('\f'); break;
                    case 'n': sb.Append('\n'); break;
                    case 'r': sb.Append('\r'); break;
                    case 't': sb.Append('\t'); break;
                    case 'u':
                        sb.Append(ReadHex4());
                        break;
                    default:
                        throw SyntaxAt(_pos - 2, "Invalid escape \\" + e + ".");
                }
            }
            var result = sb.ToString();
            if (sb.Capacity > 4096)
                _sb = null;
            CheckString(result, start);
            return result;
        }

        private char ReadHex4()
        {
            if (_text.Length - _pos < 4)
                throw Syntax("Incomplete \\u escape.");
            int v = 0;
            for (int i = 0; i < 4; i++)
            {
                char h = _text[_pos++];
                int n = h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1;
                if (n < 0)
                    throw SyntaxAt(_pos - 1, "Invalid hex digit in \\u escape.");
                v = (v << 4) | n;
            }
            return (char)v;
        }

        private void CheckString(string text, int at)
        {
            int bytes;
            try
            {
                bytes = BJUtf8.GetByteCount(text);
            }
            catch (ArgumentException)
            {
                throw SyntaxAt(at, "String with an unpaired surrogate (not valid Unicode).");
            }
            if (bytes > _limits.MaxStringBytes)
                throw new BJFormatException(BJErrorCode.LimitExceeded, "String of " + bytes + " bytes over the limit of " + _limits.MaxStringBytes + ".", at, "", BJLimitKind.StringBytes)
                    { Line = LineOf(at), Column = ColumnOf(at) };
        }

        private void Enter()
        {
            if (++_depth > _limits.MaxDepth)
                throw Error(BJErrorCode.LimitExceeded, "Nesting deeper than " + _limits.MaxDepth + ".", BJLimitKind.Depth);
        }

        private void SkipWhite()
        {
            while (_pos < _text.Length)
            {
                char c = _text[_pos];
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r')
                {
                    _pos++;
                    continue;
                }
                if (c == '/' && _pos + 1 < _text.Length && (_text[_pos + 1] == '/' || _text[_pos + 1] == '*'))
                {
                    if (!_options.AllowComments)
                        throw Syntax("Comments are not allowed (BJJsonOptions.AllowComments).");
                    if (_text[_pos + 1] == '/')
                    {
                        while (_pos < _text.Length && _text[_pos] != '\n')
                            _pos++;
                    }
                    else
                    {
                        int start = _pos;
                        _pos += 2;
                        while (_pos + 1 < _text.Length && !(_text[_pos] == '*' && _text[_pos + 1] == '/'))
                            _pos++;
                        if (_pos + 1 >= _text.Length)
                            throw SyntaxAt(start, "Unterminated comment.");
                        _pos += 2;
                    }
                    continue;
                }
                return;
            }
        }

        private void ExpectWord(string word)
        {
            if (_text.Length - _pos < word.Length || !_text.Slice(_pos, word.Length).SequenceEqual(word.AsSpan()))
                throw Syntax("Unexpected text; expected " + word + ".");
            _pos += word.Length;
        }

        private void Expect(char c)
        {
            if (_pos >= _text.Length || _text[_pos] != c)
                throw Syntax(_pos >= _text.Length ? "Expected '" + c + "', found the end of the text." : "Expected '" + c + "', found '" + _text[_pos] + "'.");
            _pos++;
        }

        private bool TryConsume(char c)
        {
            if (_pos < _text.Length && _text[_pos] == c)
            {
                _pos++;
                return true;
            }
            return false;
        }

        private static bool IsDigit(char c) => c >= '0' && c <= '9';

        private BJFormatException Syntax(string detail) => SyntaxAt(_pos, detail);

        private BJFormatException SyntaxAt(int at, string detail) =>
            new BJFormatException(BJErrorCode.JsonSyntax, detail, at) { Line = LineOf(at), Column = ColumnOf(at) };

        private BJFormatException Error(BJErrorCode code, string detail, BJLimitKind limit) =>
            new BJFormatException(code, detail, _pos, "", limit) { Line = LineOf(_pos), Column = ColumnOf(_pos) };

        private int LineOf(int at)
        {
            int line = 1;
            for (int i = 0; i < at && i < _text.Length; i++)
            {
                if (_text[i] == '\n')
                    line++;
            }
            return line;
        }

        private int ColumnOf(int at)
        {
            int column = 1;
            for (int i = Math.Min(at, _text.Length) - 1; i >= 0 && _text[i] != '\n'; i--)
                column++;
            return column;
        }
    }
}
