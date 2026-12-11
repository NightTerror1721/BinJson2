#nullable enable

using System;

namespace BinJson2
{
    /// <summary>Result of walking a raw Deflate stream (RFC 1951).</summary>
    internal enum BJDeflateScanResult
    {
        /// <summary>A block with BFINAL=1 was read to its end. Bytes after it are ignored.</summary>
        Complete,

        /// <summary>The input ended before a final block was complete (including a missing BFINAL=1 block).</summary>
        MissingFinalBlock,

        /// <summary>The stream is not a well-formed raw Deflate stream.</summary>
        Malformed,
    }

    /// <summary>
    /// Walks a raw Deflate stream without producing output. <see cref="System.IO.Compression.DeflateStream"/> cannot say
    /// whether the stream ended with a BFINAL=1 block, so the container needs this extra check before it accepts a body
    /// (spec/FORMAT.md, section 9.4 step 7; SPEC-001).
    /// <para>
    /// It parses all three block types (stored, fixed Huffman and dynamic Huffman), consumes literals, lengths and
    /// distances only to find the end of each block, and stops after the final block. Trailing bits and bytes after
    /// that block are ignored, like <c>DeflateStream</c> ignores them. It does not allocate output, and it never
    /// trusts a length or count from the stream: every read is bounded by the input span.
    /// </para>
    /// <para>
    /// Complexity is O(compressed bytes × longest Huffman code): the code tables are canonical and decoding walks one
    /// bit per level. This is a reference implementation check, not the performance path (the C++ port is).
    /// </para>
    /// </summary>
    internal static class BJDeflateValidator
    {
        private const int MaxCodeBits = 15;

        private static readonly HuffmanTable s_fixedLiterals = BuildFixedLiterals();
        private static readonly HuffmanTable s_fixedDistances = BuildFixedDistances();

        // RFC 1951, section 3.2.5: the extra bits of length codes 257…285.
        private static readonly int[] s_lengthExtra =
        {
            0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
            4, 4, 4, 4, 5, 5, 5, 5, 0,
        };

        // RFC 1951, section 3.2.5: distance codes 0…29 (30 and 31 are never produced).
        private static readonly int[] s_distanceExtra =
        {
            0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8,
            9, 9, 10, 10, 11, 11, 12, 12, 13, 13,
        };

        // RFC 1951, section 3.2.7: the order in which code-length code lengths are stored.
        private static readonly byte[] s_codeLengthOrder =
        {
            16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15,
        };

        /// <summary>
        /// Scans <paramref name="data"/>. <see cref="BJDeflateScanResult.Complete"/> means a final block was read to its
        /// end, so the stream is structurally complete; it does not check the produced byte count (the caller does).
        /// </summary>
        public static BJDeflateScanResult Scan(ReadOnlySpan<byte> data)
        {
            var reader = new BitReader(data);
            return ScanBlocks(ref reader);
        }

        private static BJDeflateScanResult ScanBlocks(ref BitReader reader)
        {
            while (true)
            {
                if (!reader.TryReadBits(1, out int finalBit) || !reader.TryReadBits(2, out int blockType))
                    return BJDeflateScanResult.MissingFinalBlock;

                BJDeflateScanResult result;
                switch (blockType)
                {
                    case 0: // stored
                        result = ReadStoredBlock(ref reader);
                        break;
                    case 1: // fixed Huffman
                        result = ReadHuffmanBlock(ref reader, s_fixedLiterals, s_fixedDistances);
                        break;
                    case 2: // dynamic Huffman
                        result = ReadDynamicBlock(ref reader);
                        break;
                    default: // BTYPE=11 is reserved
                        return BJDeflateScanResult.Malformed;
                }
                if (result != BJDeflateScanResult.Complete)
                    return result;
                if (finalBit != 0)
                    return BJDeflateScanResult.Complete; // trailing bits and bytes are not part of the stream
            }
        }

        private static BJDeflateScanResult ReadStoredBlock(ref BitReader reader)
        {
            // A stored block starts at the next byte boundary; the bits left in the current byte are padding.
            reader.AlignToByte();
            if (!reader.TryReadBits(16, out int length) || !reader.TryReadBits(16, out int complement))
                return BJDeflateScanResult.MissingFinalBlock;
            if ((length ^ 0xFFFF) != complement)
                return BJDeflateScanResult.Malformed;
            return reader.SkipBytes(length) ? BJDeflateScanResult.Complete : BJDeflateScanResult.MissingFinalBlock;
        }

        private static BJDeflateScanResult ReadHuffmanBlock(ref BitReader reader, HuffmanTable literals, HuffmanTable distances)
        {
            while (true)
            {
                if (!literals.TryDecode(ref reader, out int symbol))
                    return BJDeflateScanResult.MissingFinalBlock;
                if (symbol < 256) // literal: it produces output but its bits are already consumed
                    continue;
                if (symbol == 256) // end of block
                    return BJDeflateScanResult.Complete;
                if (symbol > 285) // 286 and 287 are part of the fixed alphabet but never valid data
                    return BJDeflateScanResult.Malformed;

                int lengthIndex = symbol - 257;
                if (!reader.TryReadBits(s_lengthExtra[lengthIndex], out _))
                    return BJDeflateScanResult.MissingFinalBlock;

                if (!distances.TryDecode(ref reader, out int distanceSymbol))
                    return BJDeflateScanResult.MissingFinalBlock;
                if (distanceSymbol > 29)
                    return BJDeflateScanResult.Malformed;
                if (!reader.TryReadBits(s_distanceExtra[distanceSymbol], out _))
                    return BJDeflateScanResult.MissingFinalBlock;
            }
        }

        private static BJDeflateScanResult ReadDynamicBlock(ref BitReader reader)
        {
            if (!reader.TryReadBits(5, out int literalBits) || !reader.TryReadBits(5, out int distanceBits) ||
                !reader.TryReadBits(4, out int codeLengthBits))
                return BJDeflateScanResult.MissingFinalBlock;

            int literalCount = literalBits + 257;
            int distanceCount = distanceBits + 1;
            int codeLengthCount = codeLengthBits + 4;
            if (literalCount > 286) // RFC 1951 allows at most 286 literal/length codes
                return BJDeflateScanResult.Malformed;

            Span<byte> codeLengthLengths = stackalloc byte[19];
            codeLengthLengths.Clear(); // only the first 'codeLengthCount' entries are transmitted
            for (int i = 0; i < codeLengthCount; i++)
            {
                if (!reader.TryReadBits(3, out int length))
                    return BJDeflateScanResult.MissingFinalBlock;
                codeLengthLengths[s_codeLengthOrder[i]] = (byte)length;
            }
            var codeLengths = HuffmanTable.TryBuild(codeLengthLengths, requireComplete: true);
            if (codeLengths == null)
                return BJDeflateScanResult.Malformed;

            Span<byte> lengths = stackalloc byte[literalCount + distanceCount];
            int filled = 0;
            while (filled < lengths.Length)
            {
                if (!codeLengths.TryDecode(ref reader, out int symbol))
                    return BJDeflateScanResult.MissingFinalBlock;
                if (symbol < 16)
                {
                    lengths[filled++] = (byte)symbol;
                }
                else if (symbol == 16)
                {
                    if (filled == 0) // nothing to repeat
                        return BJDeflateScanResult.Malformed;
                    if (!reader.TryReadBits(2, out int repeat))
                        return BJDeflateScanResult.MissingFinalBlock;
                    int count = repeat + 3;
                    if (count > lengths.Length - filled)
                        return BJDeflateScanResult.Malformed;
                    byte previous = lengths[filled - 1];
                    for (int i = 0; i < count; i++)
                        lengths[filled++] = previous;
                }
                else if (symbol == 17)
                {
                    if (!reader.TryReadBits(3, out int repeat))
                        return BJDeflateScanResult.MissingFinalBlock;
                    int count = repeat + 3;
                    if (count > lengths.Length - filled)
                        return BJDeflateScanResult.Malformed;
                    lengths.Slice(filled, count).Fill(0);
                    filled += count;
                }
                else if (symbol == 18)
                {
                    if (!reader.TryReadBits(7, out int repeat))
                        return BJDeflateScanResult.MissingFinalBlock;
                    int count = repeat + 11;
                    if (count > lengths.Length - filled)
                        return BJDeflateScanResult.Malformed;
                    lengths.Slice(filled, count).Fill(0);
                    filled += count;
                }
                else
                {
                    return BJDeflateScanResult.Malformed;
                }
            }

            // Symbols 17 and 18 write their zero runs, so every position is initialized.

            if (lengths[256] == 0) // no end-of-block code: the block could never end
                return BJDeflateScanResult.Malformed;

            var literals = HuffmanTable.TryBuild(lengths.Slice(0, literalCount), requireComplete: false);
            var distances = HuffmanTable.TryBuild(lengths.Slice(literalCount, distanceCount), requireComplete: false);
            if (literals == null || distances == null)
                return BJDeflateScanResult.Malformed;
            return ReadHuffmanBlock(ref reader, literals, distances);
        }

        private static HuffmanTable BuildFixedLiterals()
        {
            Span<byte> lengths = stackalloc byte[288];
            for (int i = 0; i < 144; i++)
                lengths[i] = 8;
            for (int i = 144; i < 256; i++)
                lengths[i] = 9;
            for (int i = 256; i < 280; i++)
                lengths[i] = 7;
            for (int i = 280; i < 288; i++)
                lengths[i] = 8;
            return HuffmanTable.TryBuild(lengths, requireComplete: false)!;
        }

        private static HuffmanTable BuildFixedDistances()
        {
            Span<byte> lengths = stackalloc byte[32];
            for (int i = 0; i < lengths.Length; i++)
                lengths[i] = 5;
            return HuffmanTable.TryBuild(lengths, requireComplete: false)!;
        }

        // ------------------------------------------------------------------ bit reader

        /// <summary>LSB-first bit reader over the compressed bytes (RFC 1951, section 3.1.1).</summary>
        private ref struct BitReader
        {
            private readonly ReadOnlySpan<byte> _data;
            private int _position;
            private int _buffer;
            private int _buffered;

            public BitReader(ReadOnlySpan<byte> data)
            {
                _data = data;
                _position = 0;
                _buffer = 0;
                _buffered = 0;
            }

            public bool TryReadBits(int count, out int value)
            {
                if (count == 0)
                {
                    value = 0;
                    return true; // extra-bit fields of length 0 always succeed
                }
                while (_buffered < count)
                {
                    if (_position >= _data.Length)
                    {
                        value = 0;
                        return false;
                    }
                    _buffer |= _data[_position++] << _buffered;
                    _buffered += 8;
                }
                value = _buffer & ((1 << count) - 1);
                _buffer >>= count;
                _buffered -= count;
                return true;
            }

            public void AlignToByte()
            {
                _buffer = 0;
                _buffered = 0;
            }

            public bool SkipBytes(int count)
            {
                if (count < 0 || count > _data.Length - _position)
                    return false;
                _position += count;
                return true;
            }
        }

        // ------------------------------------------------------------------ Huffman

        /// <summary>Canonical Huffman decoding table (RFC 1951, section 3.2.2).</summary>
        private sealed class HuffmanTable
        {
            private readonly int[] _count; // codes of each bit length, 0…15
            private readonly short[] _symbols; // symbols sorted by code length, then by symbol
            private readonly int _maxBits;

            private HuffmanTable(int[] count, short[] symbols, int maxBits)
            {
                _count = count;
                _symbols = symbols;
                _maxBits = maxBits;
            }

            /// <summary>
            /// Builds the table from code lengths. Returns null for an over-subscribed set, and for an incomplete set
            /// when <paramref name="requireComplete"/> is set (zlib's rule for the code-length alphabet).
            /// </summary>
            public static HuffmanTable? TryBuild(ReadOnlySpan<byte> lengths, bool requireComplete)
            {
                var count = new int[MaxCodeBits + 1];
                int maxBits = 0;
                for (int i = 0; i < lengths.Length; i++)
                {
                    int length = lengths[i];
                    if (length > MaxCodeBits)
                        return null;
                    if (length != 0)
                    {
                        count[length]++;
                        if (length > maxBits)
                            maxBits = length;
                    }
                }

                if (maxBits == 0)
                    return new HuffmanTable(count, Array.Empty<short>(), 0); // no symbols; decoding one is an error

                int left = 1;
                for (int bits = 1; bits <= MaxCodeBits; bits++)
                {
                    left = (left << 1) - count[bits];
                    if (left < 0)
                        return null; // over-subscribed
                }
                // RFC 1951's single one-bit code is the only legal incomplete set, and it is legal for the
                // literal/length and distance alphabets only; the code-length alphabet must be complete.
                if (left > 0 && (requireComplete || maxBits != 1))
                    return null;

                var offsets = new int[MaxCodeBits + 2];
                for (int bits = 1; bits <= MaxCodeBits; bits++)
                    offsets[bits + 1] = offsets[bits] + count[bits];
                var symbols = new short[offsets[MaxCodeBits + 1]];
                for (int symbol = 0; symbol < lengths.Length; symbol++)
                {
                    int bits = lengths[symbol];
                    if (bits != 0)
                        symbols[offsets[bits]++] = (short)symbol;
                }
                return new HuffmanTable(count, symbols, maxBits);
            }

            public bool TryDecode(ref BitReader reader, out int symbol)
            {
                symbol = -1;
                if (_maxBits == 0)
                    return false;

                int code = 0;
                int first = 0;
                int index = 0;
                for (int bits = 1; bits <= _maxBits; bits++)
                {
                    if (!reader.TryReadBits(1, out int bit))
                        return false;
                    code |= bit;
                    int count = _count[bits];
                    int offset = code - first;
                    if (offset >= 0 && offset < count)
                    {
                        int at = index + offset;
                        if ((uint)at >= (uint)_symbols.Length)
                            return false;
                        symbol = _symbols[at];
                        return true;
                    }
                    index += count;
                    first = (first + count) << 1;
                    code <<= 1;
                }
                return false;
            }
        }
    }
}
