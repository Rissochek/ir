#include "ir/text/stemmer.hpp"

#include <cstring>

#include "ir/text/utf8.hpp"

namespace ir {
namespace {

constexpr std::uint32_t kMaxCodepoints = RussianStemmer::kMaxBytes;
constexpr std::uint32_t kA = 0x0430;
constexpr std::uint32_t kE = 0x0435;
constexpr std::uint32_t kI = 0x0438;
constexpr std::uint32_t kN = 0x043D;
constexpr std::uint32_t kYa = 0x044F;
constexpr std::uint32_t kYo = 0x0451;

bool is_vowel(std::uint32_t c) noexcept {
    switch (c) {
        case 0x0430:
        case 0x0435:
        case 0x0438:
        case 0x043E:
        case 0x0443:
        case 0x044B:
        case 0x044D:
        case 0x044E:
        case 0x044F:
            return true;
        default:
            return false;
    }
}


struct Pattern {
    std::uint32_t cps[16] = {};
    std::uint8_t length = 0;
};


constexpr Pattern make_pattern(const char* text) noexcept {
    Pattern pattern;
    std::uint8_t index = 0;
    std::size_t offset = 0;
    while (text[offset] != '\0' && index < 16) {
        const auto lead = static_cast<unsigned char>(text[offset]);
        std::uint32_t codepoint = 0;
        std::size_t length = 1;
        if (lead < 0x80) {
            codepoint = lead;
        } else if ((lead & 0xE0) == 0xC0) {
            codepoint = lead & 0x1F;
            length = 2;
        } else if ((lead & 0xF0) == 0xE0) {
            codepoint = lead & 0x0F;
            length = 3;
        } else {
            codepoint = lead & 0x07;
            length = 4;
        }
        for (std::size_t k = 1; k < length; ++k) {
            codepoint = (codepoint << 6) |
                        (static_cast<unsigned char>(text[offset + k]) & 0x3F);
        }
        pattern.cps[index++] = codepoint;
        offset += length;
    }
    pattern.length = index;
    return pattern;
}

struct Among {
    Pattern pattern;
    std::int8_t result = 0;
};


constexpr Among a_0[] = {
    {make_pattern("в"), 1},        {make_pattern("ив"), 2},
    {make_pattern("ыв"), 2},       {make_pattern("вши"), 1},
    {make_pattern("ивши"), 2},     {make_pattern("ывши"), 2},
    {make_pattern("вшись"), 1},    {make_pattern("ившись"), 2},
    {make_pattern("ывшись"), 2},
};

constexpr Among a_1[] = {
    {make_pattern("ее"), 1},  {make_pattern("ие"), 1},  {make_pattern("ое"), 1},
    {make_pattern("ые"), 1},  {make_pattern("ими"), 1}, {make_pattern("ыми"), 1},
    {make_pattern("ей"), 1},  {make_pattern("ий"), 1},  {make_pattern("ой"), 1},
    {make_pattern("ый"), 1},  {make_pattern("ем"), 1},  {make_pattern("им"), 1},
    {make_pattern("ом"), 1},  {make_pattern("ым"), 1},  {make_pattern("его"), 1},
    {make_pattern("ого"), 1}, {make_pattern("ему"), 1}, {make_pattern("ому"), 1},
    {make_pattern("их"), 1},  {make_pattern("ых"), 1},  {make_pattern("ею"), 1},
    {make_pattern("ою"), 1},  {make_pattern("ую"), 1},  {make_pattern("юю"), 1},
    {make_pattern("ая"), 1},  {make_pattern("яя"), 1},
};

constexpr Among a_2[] = {
    {make_pattern("ем"), 1},  {make_pattern("нн"), 1},   {make_pattern("вш"), 1},
    {make_pattern("ивш"), 2}, {make_pattern("ывш"), 2},  {make_pattern("щ"), 1},
    {make_pattern("ющ"), 1},  {make_pattern("ующ"), 2},
};

constexpr Among a_3[] = {
    {make_pattern("сь"), 1},
    {make_pattern("ся"), 1},
};

constexpr Among a_4[] = {
    {make_pattern("ла"), 1},   {make_pattern("ила"), 2},  {make_pattern("ыла"), 2},
    {make_pattern("на"), 1},   {make_pattern("ена"), 2},  {make_pattern("ете"), 1},
    {make_pattern("ите"), 2},  {make_pattern("йте"), 1},  {make_pattern("ейте"), 2},
    {make_pattern("уйте"), 2}, {make_pattern("ли"), 1},   {make_pattern("или"), 2},
    {make_pattern("ыли"), 2},  {make_pattern("й"), 1},    {make_pattern("ей"), 2},
    {make_pattern("уй"), 2},   {make_pattern("л"), 1},    {make_pattern("ил"), 2},
    {make_pattern("ыл"), 2},   {make_pattern("ем"), 1},   {make_pattern("им"), 2},
    {make_pattern("ым"), 2},   {make_pattern("н"), 1},    {make_pattern("ен"), 2},
    {make_pattern("ло"), 1},   {make_pattern("ило"), 2},  {make_pattern("ыло"), 2},
    {make_pattern("но"), 1},   {make_pattern("ено"), 2},  {make_pattern("нно"), 1},
    {make_pattern("ет"), 1},   {make_pattern("ует"), 2},  {make_pattern("ит"), 2},
    {make_pattern("ыт"), 2},   {make_pattern("ют"), 1},   {make_pattern("уют"), 2},
    {make_pattern("ят"), 2},   {make_pattern("ны"), 1},   {make_pattern("ены"), 2},
    {make_pattern("ть"), 1},   {make_pattern("ить"), 2},  {make_pattern("ыть"), 2},
    {make_pattern("ешь"), 1},  {make_pattern("ишь"), 2},  {make_pattern("ю"), 2},
    {make_pattern("ую"), 2},
};

constexpr Among a_5[] = {
    {make_pattern("а"), 1},     {make_pattern("ев"), 1},   {make_pattern("ов"), 1},
    {make_pattern("е"), 1},     {make_pattern("ие"), 1},   {make_pattern("ье"), 1},
    {make_pattern("и"), 1},     {make_pattern("еи"), 1},   {make_pattern("ии"), 1},
    {make_pattern("ами"), 1},   {make_pattern("ями"), 1},  {make_pattern("иями"), 1},
    {make_pattern("й"), 1},     {make_pattern("ей"), 1},   {make_pattern("ией"), 1},
    {make_pattern("ий"), 1},    {make_pattern("ой"), 1},   {make_pattern("ам"), 1},
    {make_pattern("ем"), 1},    {make_pattern("ием"), 1},  {make_pattern("ом"), 1},
    {make_pattern("ям"), 1},    {make_pattern("иям"), 1},  {make_pattern("о"), 1},
    {make_pattern("у"), 1},     {make_pattern("ах"), 1},   {make_pattern("ях"), 1},
    {make_pattern("иях"), 1},   {make_pattern("ы"), 1},    {make_pattern("ь"), 1},
    {make_pattern("ю"), 1},     {make_pattern("ию"), 1},   {make_pattern("ью"), 1},
    {make_pattern("я"), 1},     {make_pattern("ия"), 1},   {make_pattern("ья"), 1},
};

constexpr Among a_6[] = {
    {make_pattern("ост"), 1},
    {make_pattern("ость"), 1},
};

constexpr Among a_7[] = {
    {make_pattern("ейше"), 1},
    {make_pattern("н"), 2},
    {make_pattern("ейш"), 1},
    {make_pattern("ь"), 3},
};

template <std::size_t N>
constexpr std::size_t count_of(const Among (&)[N]) noexcept {
    return N;
}


struct Cursor {
    std::uint32_t* text = nullptr;
    std::size_t limit = 0;
    std::size_t cursor = 0;
    std::size_t limit_backward = 0;
    std::size_t bra = 0;
    std::size_t ket = 0;
};

template <std::size_t N>
int find_among_b(Cursor& c, const Among (&table)[N]) noexcept {
    int best = 0;
    std::size_t best_length = 0;
    const std::size_t available = c.cursor - c.limit_backward;
    for (std::size_t i = 0; i < N; ++i) {
        const Pattern& pattern = table[i].pattern;
        const std::size_t length = pattern.length;
        if (length == 0 || length > available || length <= best_length) {
            continue;
        }
        bool matches = true;
        const std::size_t start = c.cursor - length;
        for (std::size_t k = 0; k < length; ++k) {
            if (c.text[start + k] != pattern.cps[k]) {
                matches = false;
                break;
            }
        }
        if (matches) {
            best_length = length;
            best = table[i].result;
        }
    }
    if (best_length > 0) {
        c.cursor -= best_length;
    }
    return best;
}

void slice_del(Cursor& c) noexcept {
    const std::size_t removed = c.ket - c.bra;
    if (removed == 0) {
        return;
    }
    std::memmove(c.text + c.bra, c.text + c.ket,
                 (c.limit - c.ket) * sizeof(std::uint32_t));
    c.limit -= removed;
    if (c.cursor >= c.ket) {
        c.cursor -= removed;
    } else if (c.cursor > c.bra) {
        c.cursor = c.bra;
    }
    c.ket = c.bra;
}


bool preceded_by_a_or_ya(const Cursor& c) noexcept {
    if (c.bra <= c.limit_backward) {
        return false;
    }
    const std::uint32_t previous = c.text[c.bra - 1];
    return previous == kA || previous == kYa;
}

void stem_in_place(Cursor& c) noexcept {

    for (std::size_t i = 0; i < c.limit; ++i) {
        if (c.text[i] == kYo) {
            c.text[i] = kE;
        }
    }
    c.cursor = c.limit;


    std::size_t pV = c.limit;
    std::size_t p2 = c.limit;
    {
        std::size_t cur = 0;
        bool ok = true;
        while (cur < c.limit && !is_vowel(c.text[cur])) {
            ++cur;
        }
        if (cur >= c.limit) {
            ok = false;
        } else {
            ++cur;
            pV = cur;
            while (cur < c.limit && is_vowel(c.text[cur])) {
                ++cur;
            }
            if (cur >= c.limit) {
                ok = false;
            } else {
                ++cur;
            }
        }
        if (ok) {
            while (cur < c.limit && !is_vowel(c.text[cur])) {
                ++cur;
            }
            if (cur >= c.limit) {
                ok = false;
            } else {
                ++cur;
            }
        }
        if (ok) {
            while (cur < c.limit && is_vowel(c.text[cur])) {
                ++cur;
            }
            if (cur < c.limit) {
                ++cur;
                p2 = cur;
            }
        }
    }

    c.cursor = c.limit;
    const std::size_t saved_limit_backward = c.limit_backward;
    c.limit_backward = pV;


    bool group1_done = false;
    c.ket = c.cursor;
    {
        const int ending = find_among_b(c, a_0);
        if (ending != 0) {
            c.bra = c.cursor;
            if (ending != 1 || preceded_by_a_or_ya(c)) {
                slice_del(c);
                group1_done = true;
            } else {
                c.cursor = c.limit;
            }
        }
    }

    if (!group1_done) {

        c.cursor = c.limit;
        c.ket = c.cursor;
        if (find_among_b(c, a_3) != 0) {
            c.bra = c.cursor;
            slice_del(c);
        }


        c.cursor = c.limit;
        const std::size_t branch_start = c.cursor;
        bool branch_done = false;

        c.ket = c.cursor;
        if (find_among_b(c, a_1) != 0) {
            c.bra = c.cursor;
            slice_del(c);
            const std::size_t after_adjective = c.cursor;
            c.ket = c.cursor;
            const int participle = find_among_b(c, a_2);
            if (participle != 0) {
                c.bra = c.cursor;
                if (participle != 1 || preceded_by_a_or_ya(c)) {
                    slice_del(c);
                } else {
                    c.cursor = after_adjective;
                    c.ket = c.cursor;
                }
            } else {
                c.cursor = after_adjective;
            }
            branch_done = true;
        }

        if (!branch_done) {
            c.cursor = branch_start;
            c.ket = c.cursor;
            const int verb = find_among_b(c, a_4);
            if (verb != 0) {
                c.bra = c.cursor;
                if (verb != 1 || preceded_by_a_or_ya(c)) {
                    slice_del(c);
                    branch_done = true;
                } else {
                    c.cursor = branch_start;
                }
            }
        }

        if (!branch_done) {
            c.cursor = branch_start;
            c.ket = c.cursor;
            if (find_among_b(c, a_5) != 0) {
                c.bra = c.cursor;
                slice_del(c);
            }
        }
    }

    c.cursor = c.limit;


    if (c.cursor > c.limit_backward && c.text[c.cursor - 1] == kI) {
        c.ket = c.cursor;
        c.cursor -= 1;
        c.bra = c.cursor;
        slice_del(c);
    }
    c.cursor = c.limit;


    c.ket = c.cursor;
    if (find_among_b(c, a_6) != 0) {
        c.bra = c.cursor;
        if (p2 <= c.bra) {
            slice_del(c);
        }
    }
    c.cursor = c.limit;


    c.ket = c.cursor;
    const int superlative = find_among_b(c, a_7);
    if (superlative != 0) {
        c.bra = c.cursor;
        if (superlative == 1) {
            slice_del(c);

            if (c.cursor > c.limit_backward && c.text[c.cursor - 1] == kN) {
                c.ket = c.cursor;
                c.cursor -= 1;
                c.bra = c.cursor;
                if (c.cursor > c.limit_backward && c.text[c.cursor - 1] == kN) {
                    slice_del(c);
                }
            }
        } else if (superlative == 2) {
            if (c.cursor > c.limit_backward && c.text[c.cursor - 1] == kN) {
                slice_del(c);
            }
        } else {
            slice_del(c);
        }
    }
    c.cursor = c.limit;
    c.limit_backward = saved_limit_backward;
}

}

std::size_t RussianStemmer::stem(StringView word, char* out, std::size_t capacity) noexcept {
    if (out == nullptr || capacity == 0) {
        return 0;
    }
    if (word.size() > kMaxBytes) {


        const std::size_t length = word.size() < capacity ? word.size() : capacity;
        std::memcpy(out, word.data(), length);
        return length;
    }

    std::uint32_t codepoints[kMaxCodepoints] = {};
    std::size_t count = 0;
    std::size_t offset = 0;
    while (offset < word.size()) {
        const Decoded decoded = utf8_decode(word, offset);
        if (decoded.length == 0) {
            break;
        }
        codepoints[count++] = decoded.codepoint;
        offset += decoded.length;
    }
    if (count == 0) {
        return 0;
    }

    Cursor cursor;
    cursor.text = codepoints;
    cursor.limit = count;
    cursor.cursor = count;
    stem_in_place(cursor);

    std::size_t written = 0;
    for (std::size_t i = 0; i < cursor.limit; ++i) {
        char encoded[4] = {};
        const std::size_t length = utf8_encode(cursor.text[i], encoded);
        if (written + length > capacity) {
            break;
        }
        std::memcpy(out + written, encoded, length);
        written += length;
    }
    return written;
}

StringView RussianStemmer::stem(StringView word) noexcept {
    const std::size_t length = stem(word, buffer_, kMaxBytes);
    return StringView(buffer_, length);
}

}
