// Strings and containers on the host's heap (d3_host_malloc.h), for host code that runs while
// the game is busy. Inside this program operator new is the game's (it defines it, as on the
// Switch), so a plain std::string or std::map takes the game's heap and its lock: a free-list walk
// under one mutex that the game's own threads hold while loading. The loose files' look-ups
// (src/mods/loose_files.cpp, src/host/pack.cpp, src/nn/fs/fs.cpp) made a few such strings for
// each of the thousands of files a new area asks about (issue 304). C++11, for the game's files.
#pragma once
#include "d3_host_malloc.h"

#include <stdlib.h>

#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace d3 {

template <class T>
struct HostAllocator {
    typedef T value_type;
    HostAllocator() {}
    template <class U>
    HostAllocator(const HostAllocator<U> &) {}
    T * allocate(size_t n)
    {
        void * p = d3_host_malloc(n * sizeof(T));
        if (!p)
        {
            abort();
        }
        return static_cast<T *>(p);
    }
    void deallocate(T * p, size_t) { d3_host_free(p); }
    template <class U>
    struct rebind {
        typedef HostAllocator<U> other;
    };
};
template <class T, class U>
bool operator==(const HostAllocator<T> &, const HostAllocator<U> &) { return true; }
template <class T, class U>
bool operator!=(const HostAllocator<T> &, const HostAllocator<U> &) { return false; }

typedef std::basic_string<char, std::char_traits<char>, HostAllocator<char> > HostString;

struct HostStringHash {
    size_t operator()(const HostString & s) const
    {
        // FNV-1a: std::hash has no overload for another allocator's string.
        size_t h = static_cast<size_t>(14695981039346656037ULL);
        for (size_t i = 0; i < s.size(); i++)
        {
            h = (h ^ static_cast<unsigned char>(s[i])) * static_cast<size_t>(1099511628211ULL);
        }
        return h;
    }
};

template <class V>
using HostStringMap = std::map<HostString, V, std::less<HostString>, HostAllocator<std::pair<const HostString, V> > >;
template <class V>
using HostStringHashMap = std::unordered_map<HostString, V, HostStringHash, std::equal_to<HostString>,
                                             HostAllocator<std::pair<const HostString, V> > >;
typedef std::unordered_set<HostString, HostStringHash, std::equal_to<HostString>, HostAllocator<HostString> > HostStringSet;
template <class T>
using HostVector = std::vector<T, HostAllocator<T> >;
template <class T>
using HostDeque = std::deque<T, HostAllocator<T> >;

}  // namespace d3
