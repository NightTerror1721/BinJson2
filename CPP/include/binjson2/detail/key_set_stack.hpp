#pragma once

// Key indices already used by each open object, so a duplicate key is rejected (the C#
// BJKeySetStack). The writer uses it now and the reader will use it for DuplicateKey.
//
// Why a single per-key stamp cannot work: a stamp array maps key index -> "which object used
// it", which only remembers the most recent user. When a nested object uses the same key
// first, it overwrites the outer object's stamp; the outer object's second occurrence then
// looks new and is accepted. The duplicate must be checked against the innermost object's own
// set, so the stack keeps one slice of indices per open object and only ever looks at the
// innermost slice.
//
// Layout: one flat vector holds the key indices of every open object back to back, and a
// second vector records where each depth starts. A pop truncates the flat vector to the start
// of the popped depth, so storage is reused across objects and documents. Below HashFrom
// indices membership is a linear scan; from HashFrom on a per-depth std::unordered_set is
// populated from the slice on first use and reused afterwards (C# does the same). An object
// with fewer than HashFrom fields never allocates.
//
// This is an implementation detail, not part of the documented API. The header lives in the
// public include tree only because Writer holds the stack by value, so the definition must be
// visible to the public header; consumers must not depend on it.

#include <binjson2/core/errors.hpp>
#include <binjson2/core/types.hpp>

#include <optional>
#include <unordered_set>
#include <vector>

namespace binjson2::detail {

class KeySetStack final {
public:
    // Linear scan for the first HashFrom indices of an object; a hash set from there on.
    static constexpr Size HashFrom = 16;
    // A set or flat buffer that grew past this is dropped on reset instead of being kept.
    static constexpr Size KeepUpTo = 4096;
    // Initial capacities, mirroring the C# arrays (64 keys, 16 depths).
    static constexpr Size InitialKeys = 64;
    static constexpr Size InitialDepth = 16;

    KeySetStack()
    {
        _keys.reserve(InitialKeys);
        _starts.resize(InitialDepth);
        _sets.resize(InitialDepth);
    }

    KeySetStack(const KeySetStack&) = default;
    KeySetStack& operator=(const KeySetStack&) = default;
    KeySetStack(KeySetStack&&) noexcept = default;
    KeySetStack& operator=(KeySetStack&&) noexcept = default;
    ~KeySetStack() = default;

    // Opens a new object. Its slice starts empty and shares the flat storage with the parent.
    void push()
    {
        if (_depth == _starts.size())
        {
            _starts.resize(_depth * 2);
            _sets.resize(_depth * 2);
        }
        _starts[_depth] = _keys.size();
        clearSet(_depth);
        ++_depth;
    }

    // Closes the innermost object and returns its slice to the parent.
    void pop()
    {
        BINJSON2_ASSERT(_depth > 0);
        --_depth;
        _keys.resize(_starts[_depth]);
        clearSet(_depth);
    }

    // Records keyIndex in the innermost object; false when that object already has it.
    [[nodiscard]] bool add(UInt32 keyIndex)
    {
        BINJSON2_ASSERT(_depth > 0);
        const Size depth = _depth - 1;
        const Size start = _starts[depth];
        const Size count = _keys.size() - start;

        if (count >= HashFrom)
        {
            std::optional<std::unordered_set<UInt32>>& set = _sets[depth];
            if (!set.has_value())
            {
                set.emplace();
            }
            if (set->empty())
            {
                set->reserve(count);
                for (Size index = start; index < _keys.size(); ++index)
                {
                    set->insert(_keys[index]);
                }
            }
            if (!set->insert(keyIndex).second)
            {
                return false;
            }
        }
        else
        {
            for (Size index = start; index < _keys.size(); ++index)
            {
                if (_keys[index] == keyIndex)
                {
                    return false;
                }
            }
        }

        _keys.push_back(keyIndex);
        return true;
    }

    // Empties every open object's set and the flat storage, keeping capacity for reuse.
    void reset() noexcept
    {
        for (Size depth = 0; depth < _depth; ++depth)
        {
            clearSet(depth);
        }
        if (_keys.capacity() > KeepUpTo)
        {
            _keys = std::vector<UInt32>{};
        }
        _keys.clear();
        _depth = 0;
    }

    // Open object count. A query for tests and diagnostics; the writer tracks its own depth.
    [[nodiscard]] Size depth() const noexcept { return _depth; }
    // Stored key indices across every open object. A query for tests and diagnostics.
    [[nodiscard]] Size size() const noexcept { return _keys.size(); }

private:
    // HashSet.Clear keeps its capacity; a set that held a huge object is dropped instead.
    void clearSet(Size depth) noexcept
    {
        std::optional<std::unordered_set<UInt32>>& set = _sets[depth];
        if (!set.has_value())
        {
            return;
        }
        if (set->size() > KeepUpTo)
        {
            set.reset();
        }
        else
        {
            set->clear();
        }
    }

    std::vector<UInt32> _keys{};
    std::vector<Size> _starts{};
    std::vector<std::optional<std::unordered_set<UInt32>>> _sets{};
    Size _depth = 0;
};

} // namespace binjson2::detail
