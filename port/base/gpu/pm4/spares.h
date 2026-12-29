#pragma once

#include <algorithm>
#include <atomic>
#include <iterator>
#include <utility>
#include <vector>

#include "render.h"

struct LayerShape {
    u32 width, height, format;

    bool operator==(const LayerShape &) const = default;
};

template <typename Picture> class Spares {
    static constexpr u32 MOST = 32, TEXEL = 4;
    static constexpr u64 ROOM = 32 << 20, REST = 30, LEAVE = 8, IDLE = 600;

    struct Spare {
        u64 key, used;
        LayerShape shape;
        Picture picture;
        bool made;

        u64 bytes(void) const { return made ? (u64)shape.width * shape.height * TEXEL : 0; }
    };

    struct Layer {
        u64 address, has, wants;
        u32 slice;
    };

    Spare spares[MOST] = {};
    std::atomic<u64> ready[MOST] = {};
    std::vector<Layer> layers;
    u32 waiting = 0;
    u64 saves = 0, copies = 0, rested = 0, refused = 0, lost = 0;

    Layer *layer(u64 address, u32 slice) {
        auto found = std::find_if(layers.begin(), layers.end(), [&](const Layer &one) { return one.address == address && one.slice == slice; });
        return found == layers.end() ? nullptr : &*found;
    }

    Layer *layer_made(u64 address, u32 slice) {
        Layer *found = layer(address, slice);
        return found ? found : &layers.emplace_back(Layer{address, 0, 0, slice});
    }

    void publish(Spare *spare, u64 now) {
        spare->used = now;
        ready[spare - spares].store(spare->key, std::memory_order_release);
    }

    u64 wanted(u64 address, u32 slice) {
        Layer *found = waiting ? layer(address, slice) : nullptr;
        if (!found || !found->wants) return 0;
        --waiting;
        return std::exchange(found->wants, 0);
    }

    Spare *find(u64 key, const LayerShape &shape, u64 now) {
        for (Spare &spare : spares)
            if (spare.key == key && spare.shape == shape) return publish(&spare, now), &spare;
        return nullptr;
    }

    Spare *room(u64 key, const LayerShape &shape, u64 now) {
        Spare *found = nullptr;
        u64 bytes = 0;
        for (Spare &spare : spares) {
            if (spare.key == key && spare.shape == shape) return &spare;
            bytes += spare.bytes();
            if (!spare.key && (spare.made ? spare.shape == shape : !found)) found = &spare;
        }
        bool fits = found && (found->made || bytes + (u64)shape.width * shape.height * TEXEL <= ROOM);
        return fits ? found : (leave(now), nullptr);
    }

    void leave(u64 now) {
        Spare *oldest = nullptr;
        for (Spare &spare : spares)
            if (spare.key && spare.used + 1 < now && (!oldest || spare.used < oldest->used)) oldest = &spare;
        if (!oldest) return;
        ready[oldest - spares].store(0, std::memory_order_release);
        oldest->used = std::min(oldest->used, now - std::min(now, REST));
    }

public:
    bool saved(u64 key) const {
        return key && std::any_of(std::begin(ready), std::end(ready), [&](const std::atomic<u64> &one) { return one.load(std::memory_order_acquire) == key; });
    }

    bool waits(void) const { return waiting; }

    void want(u64 address, u32 slice, u64 key) {
        Layer *found = layer_made(address, slice);
        waiting += !found->wants;
        found->wants = key;
    }

    void drawn(u64 address, u32 slice) {
        if (Layer *found = layer(address, slice)) found->has = 0;
    }

    void forget(u64 address) {
        for (Layer &one : layers)
            if (one.address == address) one.has = 0;
    }

    template <typename Copy> bool take(u64 address, u32 slice, const LayerShape &shape, u64 now, Copy copy) {
        u64 key = wanted(address, slice);
        if (!key) return false;
        Spare *spare = find(key, shape, now);
        if (!spare) return ++lost, false;
        Layer *kept = layer(address, slice);
        bool same = kept->has == key;
        ++(same ? rested : copies);
        if (!same) copy(spare->picture);
        kept->has = key;
        return true;
    }

    template <typename Make, typename Copy> void save(u64 address, u32 slice, u64 key, const LayerShape &shape, u64 now, Make make, Copy copy) {
        Spare *spare = room(key, shape, now);
        if (!spare) return refuse();
        if (!spare->made) spare->picture = make(shape), spare->made = true;
        copy(spare->picture);
        spare->key = key, spare->shape = shape;
        publish(spare, now);
        layer_made(address, slice)->has = key;
        ++saves;
    }

    void refuse(void) { ++refused; }

    template <typename Drop> void step(u64 now, Drop drop) {
        for (Spare &spare : spares) {
            u64 rests = now - spare.used;
            if (spare.key && rests > REST) ready[&spare - spares].store(0, std::memory_order_release);
            if (spare.key && rests > REST + LEAVE) spare.key = 0;
            if (spare.made && !spare.key && rests > IDLE) drop(spare.picture), spare = {};
        }
    }

    void print(void) const {
        if (!(saves | refused)) return;
        u32 kept = (u32)std::count_if(std::begin(spares), std::end(spares), [](const Spare &spare) { return spare.key != 0; });
        say("still lamps: %llu layers saved, %llu taken as they lay, %llu copied, %llu refused, %llu lost, %u kept", saves, rested, copies, refused, lost, kept);
    }
};
