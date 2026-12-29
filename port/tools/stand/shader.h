#pragma once

#include <algorithm>
#include <cmath>
#include <coroutine>
#include <cstdint>
#include <cstring>
#include <exception>
#include <type_traits>
#include <vector>

typedef unsigned uint;

struct Slot {
    uint8_t *cpu;
    uint64_t gpu;
    uint32_t size;
};

enum Landing { LANDING_EMPTY, LANDING_TAKEN, LANDING_NOBODY };

struct Trouble {
    uint64_t writes, first_write, last_write, lost, lost_at;
};

struct Job {
    Slot slots[32];
    const void *uniforms[16];
    uint groups[3];
    Trouble troubles[32];
    uint8_t *(*memory)(uint64_t at, uint64_t size);
    Landing (*landing)(uint64_t at);
    void (*touch)(const uint8_t *at, uint32_t size, bool write, uint32_t slot);
    bool keep;
};

struct ShaderCode {
    uint64_t hash;
    uint variant, sides[3];
    bool fast, rereads;
    void (*run)(Job &job, const uint *group);
};

namespace glsl {

template <typename T, int N> struct Vector { typedef T type __attribute__((ext_vector_type(N))); };
typedef Vector<float, 2>::type vec2;
typedef Vector<float, 3>::type vec3;
typedef Vector<float, 4>::type vec4;
typedef Vector<uint, 2>::type uvec2;
typedef Vector<uint, 3>::type uvec3;
typedef Vector<uint, 4>::type uvec4;
typedef Vector<int, 2>::type ivec2;
typedef Vector<int, 3>::type ivec3;
typedef Vector<int, 4>::type ivec4;

template <typename T> struct Cell {
    Job &job;
    uint slot;
    uint64_t at;

    uint8_t *place(bool write) const {
        const Slot &one = job.slots[slot];
        Trouble &trouble = job.troubles[slot];
        if (at + sizeof(T) <= one.size) {
            uint8_t *found = one.cpu ? one.cpu + at : job.memory(one.gpu + at, sizeof(T));
            if (!found) ++trouble.lost, trouble.lost_at = one.gpu + at;
            else if (job.touch) job.touch(found, sizeof(T), write, slot);
            return found;
        }
        Landing where = job.landing(one.gpu + at);
        if (where == LANDING_NOBODY) ++trouble.lost, trouble.lost_at = one.gpu + at;
        if (where != LANDING_TAKEN || !write) return nullptr;
        trouble.first_write = trouble.writes ? std::min(trouble.first_write, at) : at;
        trouble.last_write = std::max(trouble.last_write, at + sizeof(T));
        ++trouble.writes;
        return nullptr;
    }

    operator T() const {
        T value = 0;
        if (const uint8_t *from = place(false)) memcpy(&value, from, sizeof value);
        return value;
    }

    const Cell &operator=(T value) const {
        uint8_t *to = place(true);
        if (to && job.keep) memcpy(to, &value, sizeof value);
        return *this;
    }
    const Cell &operator=(const Cell &other) const { return *this = (T)other; }
};

template <typename T> struct Words {
    Job &job;
    uint slot;
    Cell<T> operator[](uint index) const { return {job, slot, index * (uint)sizeof(T)}; }
};

template <typename T> struct Buffer {
    Words<T> data;
};

template <typename T> struct is_cell : std::false_type {};
template <typename T> struct is_cell<Cell<T>> : std::true_type {};

template <typename V> constexpr int width_of() {
    if constexpr (std::is_arithmetic_v<V> || is_cell<V>::value) return 1;
    else return __builtin_vectorelements(V);
}

template <typename V, typename... Parts> V make(Parts... parts) {
    typedef std::remove_reference_t<decltype(std::declval<V &>()[0])> Element;
    constexpr int width = __builtin_vectorelements(V);
    Element all[4 * sizeof...(parts) + 4] = {};
    int count = 0;
    auto add = [&](auto part) {
        typedef decltype(part) Part;
        if constexpr (width_of<Part>() == 1) all[count++] = (Element)part;
        else
            for (int k = 0; k < width_of<Part>(); ++k) all[count++] = (Element)part[k];
    };
    (add(parts), ...);
    V out;
    for (int k = 0; k < width; ++k) out[k] = count == 1 ? all[0] : all[k];
    return out;
}

template <typename To, typename From> To same_bits(From from) {
    To to;
    memcpy(&to, &from, sizeof to);
    return to;
}

inline uint floatBitsToUint(float value) { return same_bits<uint>(value); }
inline int floatBitsToInt(float value) { return same_bits<int>(value); }
inline float uintBitsToFloat(uint value) { return same_bits<float>(value); }
inline vec2 uintBitsToFloat(uvec2 value) { return same_bits<vec2>(value); }
inline uvec2 floatBitsToUint(vec2 value) { return same_bits<uvec2>(value); }
inline vec3 uintBitsToFloat(uvec3 value) { return same_bits<vec3>(value); }
inline uvec3 floatBitsToUint(vec3 value) { return same_bits<uvec3>(value); }
inline vec4 uintBitsToFloat(uvec4 value) { return same_bits<vec4>(value); }
inline uvec4 floatBitsToUint(vec4 value) { return same_bits<uvec4>(value); }
inline vec4 uintBitsToFloat(vec4 grey) { return grey; }
inline vec2 unpackHalf2x16(uint value) { return vec2{(float)same_bits<__fp16>((uint16_t)value), (float)same_bits<__fp16>((uint16_t)(value >> 16))}; }
inline float intBitsToFloat(int value) { return same_bits<float>(value); }
inline uint64_t packUint2x32(uvec2 value) { return value.x | (uint64_t)value.y << 32; }
inline uvec2 unpackUint2x32(uint64_t value) { return make<uvec2>((uint)value, (uint)(value >> 32)); }
inline int bitfieldExtract(int value, int from, int bits) { return bits ? (int)((uint)value << (32 - bits - from)) >> (32 - bits) : 0; }
inline uint bitfieldExtract(uint value, int from, int bits) { return bits ? value << (32 - bits - from) >> (32 - bits) : 0; }
inline uint bitfieldInsert(uint base, uint value, int from, int bits) {
    uint mask = (bits == 32 ? ~0u : (1u << bits) - 1) << from;
    return (base & ~mask) | (value << from & mask);
}
inline int bitCount(uint value) { return __builtin_popcount(value); }
inline int findLSB(uint value) { return value ? __builtin_ctz(value) : -1; }
inline int findMSB(uint value) { return value ? 31 - __builtin_clz(value) : -1; }
inline void umulExtended(uint a, uint b, uint &high, uint &low) {
    uint64_t whole = (uint64_t)a * b;
    high = (uint)(whole >> 32), low = (uint)whole;
}
inline float inversesqrt(float x) { return 1 / sqrtf(x); }
inline float fract(float x) { return x - floorf(x); }
inline float roundEven(float x) { return nearbyintf(x); }
inline float sqrt(float x) { return sqrtf(x); }
inline float sin(float x) { return sinf(x); }
inline float cos(float x) { return cosf(x); }
inline float log2(float x) { return log2f(x); }
inline float exp2(float x) { return exp2f(x); }
inline float floor(float x) { return floorf(x); }
inline float ceil(float x) { return ceilf(x); }
inline float trunc(float x) { return truncf(x); }
inline float fma(float a, float b, float c) { return fmaf(a, b, c); }
inline float pow(float a, float b) { return powf(a, b); }
inline float dot(vec3 a, vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float dot(vec4 a, vec4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline vec3 cross(vec3 a, vec3 b) { return make<vec3>(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
inline bool isnan(float x) { return __builtin_isnan(x); }
inline bool isinf(float x) { return __builtin_isinf(x); }
inline float abs(float x) { return fabsf(x); }
inline int abs(int x) { return x < 0 ? -x : x; }
inline int sign(int x) { return (x > 0) - (x < 0); }
#define PAIRWISE(T) \
    inline T min(T a, T b) { return b < a ? b : a; } \
    inline T max(T a, T b) { return a < b ? b : a; } \
    inline T clamp(T x, T low, T high) { return min(max(x, low), high); }
PAIRWISE(float)
PAIRWISE(int)
PAIRWISE(uint)
#undef PAIRWISE

template <typename Place, typename T, typename Work> T atomic(Place &&place, T value, Work work) {
    T old = place;
    place = work(old, value);
    return old;
}
template <typename Place> uint atomicAdd(Place &&place, uint value) { return atomic(place, value, [](uint a, uint b) { return a + b; }); }
template <typename Place> uint atomicMin(Place &&place, uint value) { return atomic(place, value, [](uint a, uint b) { return std::min(a, b); }); }
template <typename Place> uint atomicMax(Place &&place, uint value) { return atomic(place, value, [](uint a, uint b) { return std::max(a, b); }); }
template <typename Place> uint atomicAnd(Place &&place, uint value) { return atomic(place, value, [](uint a, uint b) { return a & b; }); }
template <typename Place> uint atomicOr(Place &&place, uint value) { return atomic(place, value, [](uint a, uint b) { return a | b; }); }
template <typename Place> uint atomicExchange(Place &&place, uint value) { return atomic(place, value, [](uint, uint b) { return b; }); }

struct Picture {
    int number;
};
constexpr float GREY = 0.5f;
template <typename... Rest> vec4 texelFetch(Picture, Rest...) { return make<vec4>(GREY); }
template <typename... Rest> vec4 textureLod(Picture, Rest...) { return make<vec4>(GREY); }
template <typename... Rest> vec4 textureLodOffset(Picture, Rest...) { return make<vec4>(GREY); }
template <typename... Rest> vec4 textureGather(Picture, Rest...) { return make<vec4>(GREY); }
template <typename... Rest> vec4 textureGatherOffset(Picture, Rest...) { return make<vec4>(GREY); }
template <typename... Rest> vec4 imageLoad(Picture, Rest...) { return make<vec4>(GREY); }
template <typename... Rest> void imageStore(Picture, Rest...) {}

inline void groupMemoryBarrier() {}
inline void memoryBarrier() {}
inline void memoryBarrierShared() {}
inline void memoryBarrierBuffer() {}
inline void memoryBarrierImage() {}
inline void subgroupBarrier() {}
inline void subgroupMemoryBarrier() {}
inline void subgroupMemoryBarrierShared() {}
inline void subgroupMemoryBarrierBuffer() {}
inline void subgroupMemoryBarrierImage() {}
inline uint subgroupBallotFindLSB(uvec4 ballot) { return (uint)findLSB(ballot.x); }
inline uint subgroupBallotFindMSB(uvec4 ballot) { return (uint)findMSB(ballot.x); }

enum StopKind { STOP_NONE, STOP_BARRIER, STOP_ANY, STOP_ALL, STOP_BALLOT, STOP_SHOUT, STOP_OVER };
constexpr uint WAVE = 32, FIRST = ~0u;

struct Lane {
    uvec3 local, group;
    uint index, word, from, result;
    int line;
    StopKind kind;
    std::coroutine_handle<> next;

    struct Stop {
        Lane &lane;
        bool await_ready() const { return false; }
        void await_suspend(std::coroutine_handle<> handle) const { lane.next = handle; }
        uint await_resume() const { return lane.result; }
    };
    Stop stop(StopKind what, int where, uint value = 0, uint whose = 0) {
        kind = what, line = where, word = value, from = whose;
        return {*this};
    }
};

struct Task {
    struct promise_type {
        Task get_return_object() { return {std::coroutine_handle<promise_type>::from_promise(*this)}; }
        std::suspend_always initial_suspend() { return {}; }
        std::suspend_always final_suspend() noexcept { return {}; }
        void return_void() {}
        void unhandled_exception() { std::terminate(); }
    };
    std::coroutine_handle<promise_type> handle;
};

template <typename T> uint word_of(T value) {
    uint out = 0;
    memcpy(&out, &value, sizeof value);
    return out;
}
template <typename T> T value_of(uint word) {
    T out;
    memcpy(&out, &word, sizeof out);
    return out;
}

inline bool wave_answer(Lane *lanes, uint count) {
    bool answered = false;
    for (uint k = 0; k < count; ++k) {
        StopKind kind = lanes[k].kind;
        if (kind < STOP_ANY || kind > STOP_SHOUT) continue;
        uint ballot = 0, here = 0, first = FIRST;
        for (uint n = k; n < count; ++n) {
            if (lanes[n].kind != kind || lanes[n].line != lanes[k].line) continue;
            here |= 1u << n;
            if (lanes[n].word) ballot |= 1u << n;
            if (first == FIRST) first = n;
        }
        for (uint n = k; n < count; ++n) {
            Lane &lane = lanes[n];
            if (!(here >> n & 1)) continue;
            uint whose = lane.from == FIRST ? first : lane.from % count;
            lane.result = kind == STOP_ANY ? ballot != 0 : kind == STOP_ALL ? ballot == here : kind == STOP_BALLOT ? ballot : lanes[whose].word;
        }
        for (uint n = k; n < count; ++n)
            if (here >> n & 1) lanes[n].kind = STOP_NONE;
        answered = true;
    }
    return answered;
}

template <typename Start> void group_run(const uint *sides, const uint *group, Start start) {
    uint count = sides[0] * sides[1] * sides[2];
    std::vector<Lane> lanes(count);
    std::vector<Task> tasks;
    for (uint k = 0; k < count; ++k) {
        lanes[k] = {make<uvec3>(k % sides[0], k / sides[0] % sides[1], k / sides[0] / sides[1]), make<uvec3>(group[0], group[1], group[2]), k, 0, 0, 0, 0, STOP_NONE, {}};
        tasks.push_back(start(lanes[k]));
        lanes[k].next = tasks[k].handle;
    }
    for (;;) {
        for (uint k = 0; k < count; ++k) {
            if (lanes[k].kind != STOP_NONE) continue;
            lanes[k].kind = STOP_OVER;
            lanes[k].next.resume();
        }
        bool answered = false;
        for (uint k = 0; k < count; k += WAVE) answered |= wave_answer(&lanes[k], std::min(WAVE, count - k));
        if (answered) continue;
        bool released = false;
        for (Lane &lane : lanes)
            if (lane.kind == STOP_BARRIER) lane.kind = STOP_NONE, released = true;
        if (!released) break;
    }
    for (Task &task : tasks) task.handle.destroy();
}

}
