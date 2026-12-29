#pragma once

#include "render.h"

template <typename Image> struct Loan {
    static constexpr u32 CALM = 60, STENCIL = 0xFF, DEPTH = 0x100, ALL = DEPTH | STENCIL;
    enum State { NOTHING, WATCHED, HELD, RETURNED, LOST };

    Image *first, *second, *owner, *borrower;
    u64 frame, given, returned, missed;
    u32 other, differs, calm;
    State state;

    bool copied(Image *source, Image *target, bool wanted, u64 now) {
        if (source != second || !wanted || state > WATCHED) {
            first = source, second = target, other = 0;
            return false;
        }
        owner = first, borrower = target, frame = now, differs = other;
        state = calm < CALM ? WATCHED : HELD;
        ++calm;
        given += state == HELD;
        return state == HELD;
    }

    Image *holder(Image *image) const { return image == borrower && state == HELD ? owner : image; }

    Image *read(Image *image, u32 bits, u64 now) {
        if (image != borrower || state == NOTHING) return image;
        bool wrong = state == LOST || (state != WATCHED && bits & differs);
        missed += wrong;
        if (wrong || now != frame || bits & differs) calm = 0;
        return holder(image);
    }

    bool written(Image *image, u32 bits, u64 now) {
        if (image == second || (image == first && bits & DEPTH)) first = second = nullptr;
        else if (image == first) other |= bits;
        if (state != HELD || (image != owner && image != borrower)) return false;
        if (image == borrower || now == frame) return true;
        state = LOST;
        return false;
    }

    void covered(const Image *image) {
        if (image == borrower) state = NOTHING, borrower = nullptr;
    }

    bool gone(const Image *image) {
        if (image == first || image == second) first = second = nullptr;
        covered(image);
        return image == owner && state == HELD;
    }
};
