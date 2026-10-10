#include "catalogue/reader.h"
#include <cassert>
#include <cstdio>
#include <vector>

struct Fixture {
    std::vector<unsigned char> bytes = std::vector<unsigned char>(8);

    template <class T> size_t append(T value) {
        const auto offset = bytes.size();
        bytes.resize(offset + sizeof(value));
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
        return offset;
    }

    template <class T> void set(size_t offset, T value) { std::memcpy(bytes.data() + offset, &value, sizeof(value)); }

    uint32_t ascii(const char *value) {
        const auto count = uint32_t(std::strlen(value));
        append(count);
        const auto offset = uint32_t(bytes.size());
        bytes.insert(bytes.end(), value, value + count);
        return offset;
    }

    uint32_t utf16(const std::u16string &value) {
        append(uint32_t(value.size() * 2));
        const auto offset = uint32_t(bytes.size());
        for (auto unit : value)
            append(uint16_t(unit));
        return offset | 0x80000000;
    }

    uint32_t chain(uint32_t head, uint32_t tail = UINT32_MAX) {
        const auto offset = uint32_t(append(head));
        append(tail);
        return offset | 0x40000000;
    }

    Catalogue::Reader reader() const { return {bytes.data(), bytes.size()}; }
};

int main() {
    Fixture fixture;
    const auto root = fixture.ascii("Assets");
    const auto path = fixture.chain(fixture.ascii("Fish"), fixture.chain(root));
    const auto name = fixture.utf16(u"\u9b5a\U0001f420");
    const auto empty = fixture.ascii("");
    const auto object = uint32_t(fixture.append(path));
    fixture.append(uint16_t('/'));
    const auto key = fixture.append(uint32_t(123));
    fixture.append(object);
    auto reader = fixture.reader();
    std::u16string text;
    assert(reader.text(root, text) && text == u"Assets");
    assert(reader.text(name, text) && text == u"\u9b5a\U0001f420");
    assert(reader.text(empty, text) && text.empty());
    assert(reader.text(path, text, '/') && text == u"Assets/Fish");
    assert(reader.key(key, text) && text == u"Assets/Fish");
    assert(!reader.text(UINT32_MAX, text));
    assert(!reader.text(0, text));
    assert(!reader.key(SIZE_MAX, text));
    uint64_t value;
    assert(!reader.read(SIZE_MAX, value));
    assert(!reader.span(reader.size, 1));
    assert(reader.span(reader.size, 0));
    auto truncated = reader;
    truncated.size = key + 7;
    assert(!truncated.key(key, text));

    Fixture malformed;
    auto cycle = malformed.chain(malformed.ascii("x"));
    malformed.set(size_t(cycle & 0x3fffffff) + 4, cycle & 0x3fffffff);
    assert(!malformed.reader().text(cycle, text, '/'));
    auto non_ascii = malformed.ascii("x");
    malformed.bytes[non_ascii] = 128;
    assert(!malformed.reader().text(non_ascii, text));
    auto odd = malformed.utf16(u"x");
    malformed.set((odd & 0x3fffffff) - 4, uint32_t(1));
    assert(!malformed.reader().text(odd, text));
    auto excessive = malformed.ascii("x");
    malformed.set(excessive - 4, UINT32_MAX);
    assert(!malformed.reader().text(excessive, text));
    assert(Catalogue::hash(u"", 0) == 14695981039346656037ull);
    assert(Catalogue::hash(u"Assets/Fish", 11) != Catalogue::hash(u"Assets/Fish2", 12));
    assert(Catalogue::hash(u"\u9b5a", 1) != Catalogue::hash(u"\u9b5b", 1));
    std::puts("catalogue reader: bounds, UTF16, chained keys and malformed data passed");
}
