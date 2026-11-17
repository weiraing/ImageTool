#pragma once

// MSVC std::sort（introsort）的逐字节复刻 —— 三个填充算法的输出都依赖它的不稳定
// 顺序，⚠️ 不能换 libstdc++ 的 std::sort，也不能换 stable_sort。

#include <utility>

namespace algo {
namespace detail {

constexpr int kMsvcIsortMax = 32;

// 「键降序」比较子（候选表按 .key 从大到小排）。
struct KeyDescLess {
    template <class T>
    bool operator()(const T &a, const T &b) const { return a.key > b.key; }
};

template <class T, class Less>
inline void msvcMed3(T *a, int i, int j, int k, const Less &less)
{
    if (less(a[j], a[i]))
        std::swap(a[i], a[j]);
    if (less(a[k], a[j])) {
        std::swap(a[j], a[k]);
        if (less(a[j], a[i]))
            std::swap(a[i], a[j]);
    }
}

template <class T, class Less>
void msvcGuessMedian(T *a, int first, int mid, int last, const Less &less)
{
    const int count = last - first;
    if (count > 40) {
        const int step = (count + 1) >> 3;
        const int two = step << 1;
        msvcMed3(a, first, first + step, first + two, less);
        msvcMed3(a, mid - step, mid, mid + step, less);
        msvcMed3(a, last - two, last - step, last, less);
        msvcMed3(a, first + step, mid, last - step, less);
    } else {
        msvcMed3(a, first, mid, last, less);
    }
}

template <class T, class Less>
void msvcInsertionSort(T *a, int first, int last, const Less &less)
{
    if (first == last)
        return;
    for (int mid = first + 1; mid != last; ++mid) {
        const T val = a[mid];
        int hole = mid;
        if (less(val, a[first])) {
            for (int i = mid; i > first; --i)
                a[i] = a[i - 1];
            a[first] = val;
        } else {
            int prev = hole;
            for (;;) {
                --prev;
                if (!less(val, a[prev]))
                    break;
                a[hole] = a[prev];
                hole = prev;
            }
            a[hole] = val;
        }
    }
}

// _Pop_heap_hole_by_index。⚠️ val 必须按值传：函数会先写 a[first+hole]。
template <class T, class Less>
void msvcPopHeapHole(T *a, int first, int hole, int bottom, T val, const Less &less)
{
    const int top = hole;
    const int maxNonLeaf = (bottom - 1) >> 1;
    while (hole < maxNonLeaf) {
        int idx = 2 * hole + 1;
        if (!less(a[first + idx + 1], a[first + idx]))
            ++idx;
        a[first + hole] = a[first + idx];
        hole = idx;
    }
    if (hole == maxNonLeaf && (bottom & 1) == 0) {
        const int idx = 2 * hole + 1;
        a[first + hole] = a[first + idx];
        hole = idx;
    }
    while (top < hole) {
        const int parent = (hole - 1) >> 1;
        if (!less(a[first + parent], val))
            break;
        a[first + hole] = a[first + parent];
        hole = parent;
    }
    a[first + hole] = val;
}

template <class T, class Less>
void msvcMakeHeap(T *a, int first, int last, const Less &less)
{
    const int bottom = last - first;
    if (bottom < 2)
        return;
    for (int hole = bottom >> 1; hole > 0;) {
        --hole;
        msvcPopHeapHole(a, first, hole, bottom, a[first + hole], less);
    }
}


// AntiWatermark（awSort）口径（= MSVC _Pop_heap_unchecked）。
struct HeapPopAntiWm {
    template <class T, class Less>
    static void finish(T *a, int first, int last, const Less &less)
    {
        int bottom = last - first;
        if (bottom < 2)
            return;
        --last;
        for (;;) {
            if (bottom > 1) {
                const T val = a[last];
                a[last] = a[first];
                msvcPopHeapHole(a, first, 0, last - first, val, less);
            }
            --last;
            bottom = last - first + 1;
            if (bottom <= 1)
                break;
        }
    }
};

// HitPaw（hpSort）口径。
struct HeapPopHitPaw {
    template <class T, class Less>
    static void finish(T *a, int first, int last, const Less &less)
    {
        while (last - first > 1) {
            std::swap(a[first], a[last - 1]);
            const T val = a[last - 1];
            msvcPopHeapHole(a, first, 0, (last - first) - 1, val, less);
            --last;
        }
    }
};

struct MsvcRange {
    int pfirst = 0;
    int plast = 0;
};

template <class T, class Less>
MsvcRange msvcPartition(T *a, int first, int last, const Less &less)
{
    const int mid = first + ((last - first) >> 1);
    msvcGuessMedian(a, first, mid, last - 1, less);
    int pfirst = mid;
    int plast = mid + 1;
    while (first < pfirst && !less(a[pfirst - 1], a[pfirst]) && !less(a[pfirst], a[pfirst - 1]))
        --pfirst;
    while (plast < last && !less(a[pfirst], a[plast]) && !less(a[plast], a[pfirst]))
        ++plast;

    int gfirst = plast;
    int glast = pfirst;
    for (;;) {
        for (; gfirst < last;) {
            if (less(a[pfirst], a[gfirst])) {
                ++gfirst;
                continue;
            }
            if (less(a[gfirst], a[pfirst]))
                break;
            if (plast != gfirst)
                std::swap(a[plast], a[gfirst]);
            ++plast;
            ++gfirst;
        }
        for (; first < glast;) {
            if (less(a[glast - 1], a[pfirst])) {
                --glast;
                continue;
            }
            if (less(a[pfirst], a[glast - 1]))
                break;
            --pfirst;
            if (pfirst != glast - 1)
                std::swap(a[pfirst], a[glast - 1]);
            --glast;
        }
        if (glast == first && gfirst == last) {
            MsvcRange r;
            r.pfirst = pfirst;
            r.plast = plast;
            return r;
        }
        if (glast == first) {
            if (plast != gfirst)
                std::swap(a[pfirst], a[plast]);
            ++plast;
            std::swap(a[pfirst], a[gfirst]);
            ++pfirst;
            ++gfirst;
        } else if (gfirst == last) {
            --glast;
            --pfirst;
            if (glast != pfirst)
                std::swap(a[glast], a[pfirst]);
            --plast;
            std::swap(a[pfirst], a[plast]);
        } else {
            --glast;
            std::swap(a[gfirst], a[glast]);
            ++gfirst;
        }
    }
}

template <class T, class Less, class HeapPop>
void msvcSort(T *a, int first, int last, int ideal, const Less &less)
{
    for (;;) {
        const int count = last - first;
        if (count <= kMsvcIsortMax) {
            msvcInsertionSort(a, first, last, less);
            return;
        }
        if (ideal < 1) {
            msvcMakeHeap(a, first, last, less);
            HeapPop::finish(a, first, last, less);
            return;
        }
        const MsvcRange m = msvcPartition(a, first, last, less);
        ideal = (ideal >> 1) + (ideal >> 2);
        if (m.pfirst - first < last - m.plast) {
            msvcSort<T, Less, HeapPop>(a, first, m.pfirst, ideal, less);
            first = m.plast;
        } else {
            msvcSort<T, Less, HeapPop>(a, m.plast, last, ideal, less);
            last = m.pfirst;
        }
    }
}


template <class T, class Less>
void awSort(T *a, int first, int last, int ideal, const Less &less)
{
    msvcSort<T, Less, HeapPopAntiWm>(a, first, last, ideal, less);
}

template <class T, class Less>
void hpSort(T *a, int first, int last, int ideal, const Less &less)
{
    msvcSort<T, Less, HeapPopHitPaw>(a, first, last, ideal, less);
}

} // namespace detail
} // namespace algo
